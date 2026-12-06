#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

MYMODCFG(local.skinfaction, SkinFaction, 1.0, user)

// ===================== AJUSTES (edite aqui) =====================
// SUA SKIN, SUA FACCAO: a skin que voce usa define quem e amigo e quem e inimigo.
// ETAPA 1 = so detecta a faccao da skin e avisa na tela
// ETAPA 2 = + relacionamentos: sua gangue vira amiga, as outras te tratam como os Ballas tratam o CJ
// ETAPA 3 = + recrutar membros da sua faccao (troca a checagem "e Grove?" pela sua gangue)
#define STAGE     3
// ================================================================

#define OFF_MODEL    0x26
#define OFF_PEDTYPE  0x59C
#define MAX_MODELS   1000
#define GANG_FIRST   7
#define GANG_LAST    16
#define T_PLAYER1    0
#define T_BALLAS     7
#define T_GROVE      8

typedef unsigned (*GetAcq_t)(int acq, int type);
typedef void     (*SetAcq_t)(int acq, int type, unsigned flag);
typedef unsigned (*GetFlag_t)(int type);
typedef uint8_t  (*IsAlive_t)(void* ped);
typedef void     (*Help_t)(const char*, uint16_t*, bool, bool, bool, unsigned);

static GetAcq_t   GetAcq;
static SetAcq_t   SetAcq;
static SetAcq_t   ClrAcq;
static GetFlag_t  GetFlag;
static IsAlive_t  IsAlive;
static Help_t     SetHelpMessage;
static uint32_t*  g_timeMs  = nullptr;
static uint8_t**  g_pedPool = nullptr;
static uintptr_t  g_base    = 0;

static unsigned g_van[17][5];
static bool     g_haveSnap  = false;
static int      g_acqFriendly = -1;
static int      g_acqRival    = -1;

static int      g_modelType[MAX_MODELS];
static int      g_applied   = -2;
static uint32_t g_lastScan  = 0;
static uint32_t g_lastTick  = 0;
static void*    g_lastPlayer = nullptr;
static bool     g_canPatch  = false;

static const uint32_t kRecruitSites[6] = { 0x4c6254, 0x4c6358, 0x4c64c0, 0x4c7c22, 0x4c8582, 0x4c9d14 };

static const char* FactionName(int t)
{
    switch(t)
    {
        case 7:  return "Ballas";
        case 8:  return "Grove Street";
        case 9:  return "Vagos";
        case 10: return "Rifa";
        case 11: return "Da Nang Boys";
        case 12: return "Mafia";
        case 13: return "Triads";
        case 14: return "Aztecas";
        case 15: return "Gangue 9";
        case 16: return "Gangue 10";
        default: return "nenhuma";
    }
}

static void Say(const char* txt)
{
    uint16_t wide[96];
    int i = 0;
    for(; txt[i] && i < 95; ++i) wide[i] = (uint16_t)(uint8_t)txt[i];
    wide[i] = 0;
    SetHelpMessage("SKFAC", wide, true, false, false, 3500);
}

static void Seed(int a, int b, int type) { for(int m = a; m <= b; ++m) g_modelType[m] = type; }
static void SeedModels()
{
    Seed(102, 104, 7);
    Seed(105, 107, 8);
    Seed(269, 271, 8);
    Seed(108, 110, 9);
    Seed(173, 175, 10);
    Seed(121, 123, 11);
    Seed(117, 118, 13);
    g_modelType[120] = 13;
    Seed(114, 116, 14);
}

static int FactionOfModel(int model)
{
    if(model == 0) return T_GROVE;
    if(model > 0 && model < MAX_MODELS) return g_modelType[model];
    return 0;
}

static void Snapshot()
{
    for(int t = 0; t <= GANG_LAST; ++t) for(int a = 0; a < 5; ++a) g_van[t][a] = GetAcq(a, t);
    unsigned P = GetFlag(T_PLAYER1), G2 = GetFlag(T_GROVE);
    g_acqFriendly = -1; g_acqRival = -1;
    for(int a = 0; a < 5; ++a) if(g_van[T_GROVE][a]  & P) g_acqFriendly = a;
    for(int a = 0; a < 5; ++a) if(g_van[T_BALLAS][a] & P) g_acqRival = a;
    if(g_acqRival < 0) for(int a = 0; a < 5; ++a) if(g_van[T_BALLAS][a] & G2) g_acqRival = a;
    g_haveSnap = true;
}

#if STAGE >= 2
static void RestoreVanilla()
{
    unsigned P = GetFlag(T_PLAYER1);
    for(int t = GANG_FIRST; t <= GANG_LAST; ++t)
    {
        int home = -1;
        for(int a = 0; a < 5; ++a) if(g_van[t][a] & P) home = a;
        for(int a = 0; a < 5; ++a) ClrAcq(a, t, P);
        if(home >= 0) SetAcq(home, t, P);
    }
}
static void ApplyRelations(int faction)
{
    if(faction == 0 || faction == T_GROVE) { RestoreVanilla(); return; }
    unsigned P = GetFlag(T_PLAYER1);
    for(int t = GANG_FIRST; t <= GANG_LAST; ++t)
    {
        for(int a = 0; a < 5; ++a) ClrAcq(a, t, P);
        if(t == faction) { if(g_acqFriendly >= 0) SetAcq(g_acqFriendly, t, P); }
        else             { if(g_acqRival    >= 0) SetAcq(g_acqRival,    t, P); }
    }
}
#endif

#if STAGE >= 3
static void PatchRecruit(int type)
{
    if(!g_canPatch) return;
    for(int i = 0; i < 6; ++i)
    {
        uintptr_t a = g_base + kRecruitSites[i];
        aml->Unprot(a, 2);
        aml->Write8(a, (uint8_t)type);
    }
}
#endif

static void ApplyAll(int faction)
{
#if STAGE >= 2
    ApplyRelations(faction);
#endif
#if STAGE >= 3
    PatchRecruit((faction >= GANG_FIRST && faction <= GANG_LAST) ? faction : T_GROVE);
#endif
}

static void Learn()
{
    uint8_t* pool = g_pedPool ? *g_pedPool : nullptr;
    if(!pool) return;
    uint8_t* objects = *(uint8_t**)(pool + 0);
    uint8_t* flags   = *(uint8_t**)(pool + 4);
    int size         = *(int*)(pool + 8);
    if(!objects || !flags || size <= 0) return;
    if(size > 140) size = 140;
    for(int i = 0; i < size; ++i)
    {
        if(flags[i] & 0x80) continue;
        uint8_t* p = objects + (size_t)i * 0x7CC;
        int model = *(uint16_t*)(p + OFF_MODEL);
        int type  = *(int*)(p + OFF_PEDTYPE);
        if(model > 0 && model < MAX_MODELS && type >= GANG_FIRST && type <= GANG_LAST) g_modelType[model] = type;
    }
}

DECL_HOOKv(PedType_Save)
{
#if STAGE >= 2
    if(g_haveSnap) RestoreVanilla();
#endif
    PedType_Save();
#if STAGE >= 2
    if(g_haveSnap) ApplyRelations(g_applied);
#endif
}
DECL_HOOKv(PedType_Load)
{
    PedType_Load();
    g_applied = -2;
}

DECL_HOOKv(PlayerPed_ProcessControl, void* self)
{
    PlayerPed_ProcessControl(self);

    uint32_t now = *g_timeMs;
    if(self != g_lastPlayer || now < g_lastTick) { g_lastPlayer = self; g_applied = -2; g_lastScan = now; }
    g_lastTick = now;

    if(!g_haveSnap) Snapshot();

    if(now - g_lastScan > 1000) { g_lastScan = now; Learn(); }

    int model   = *(uint16_t*)((uint8_t*)self + OFF_MODEL);
    int faction = FactionOfModel(model);
    if(faction != g_applied)
    {
        bool first = (g_applied == -2);
        g_applied = faction;
        ApplyAll(faction);
        if(!(first && faction == T_GROVE))
        {
            char msg[96];
            if(faction == 0) snprintf(msg, sizeof(msg), "Skin %d: sem faccao.", model);
            else             snprintf(msg, sizeof(msg), "Faccao: %s (skin %d)", FactionName(faction), model);
            Say(msg);
        }
    }
}

extern "C" void OnModLoad()
{
    void* h = aml->GetLibHandle("libGTASA.so");
    if(!h) return;
    g_base = aml->GetLib("libGTASA.so");

    GetAcq  = (GetAcq_t)aml->GetSym(h, "_ZN8CPedType23GetPedTypeAcquaintancesEii");
    SetAcq  = (SetAcq_t)aml->GetSym(h, "_ZN8CPedType24SetPedTypeAsAcquaintanceEiij");
    ClrAcq  = (SetAcq_t)aml->GetSym(h, "_ZN8CPedType26ClearPedTypeAsAcquaintanceEiij");
    GetFlag = (GetFlag_t)aml->GetSym(h, "_ZN8CPedType10GetPedFlagEi");
    IsAlive = (IsAlive_t)aml->GetSym(h, "_ZNK4CPed7IsAliveEv");
    SetHelpMessage = (Help_t)aml->GetSym(h, "_ZN4CHud14SetHelpMessageEPKcPtbbbj");
    g_timeMs  = (uint32_t*)aml->GetSym(h, "_ZN6CTimer22m_snTimeInMillisecondsE");
    g_pedPool = (uint8_t**)aml->GetSym(h, "_ZN6CPools11ms_pPedPoolE");
    void* pc  = (void*)aml->GetSym(h, "_ZN10CPlayerPed14ProcessControlEv");
    void* sv  = (void*)aml->GetSym(h, "_ZN8CPedType4SaveEv");
    void* ld  = (void*)aml->GetSym(h, "_ZN8CPedType4LoadEv");

    if(!GetAcq || !SetAcq || !ClrAcq || !GetFlag || !IsAlive || !SetHelpMessage || !g_timeMs ||
       !g_pedPool || !pc || !sv || !ld || !g_base) return;

#if STAGE >= 3
    g_canPatch = true;
    for(int i = 0; i < 6; ++i)
    {
        uintptr_t a = g_base + kRecruitSites[i];
        uint8_t imm = aml->Read8(a), op = aml->Read8(a + 1);
        if(imm != 8 || (op != 0x28 && op != 0x29)) g_canPatch = false;
    }
#endif

    SeedModels();
    HOOKSYM(PedType_Save, h, "_ZN8CPedType4SaveEv");
    HOOKSYM(PedType_Load, h, "_ZN8CPedType4LoadEv");
    HOOKSYM(PlayerPed_ProcessControl, h, "_ZN10CPlayerPed14ProcessControlEv");
}
