#include <mod/amlmod.h>
#include <stdint.h>
#include <stdlib.h>

MYMOD(local.gangtactical, GangTactical, 1.0, user)

#define HOOK_SYM(sym, fn, orig) \
    if (uintptr_t _a = aml->GetSym(hGTASA, sym)) \
        aml->Hook((void*)_a, (void*)(fn), (void**)&(orig))

#define PED_STRIDE       0x7CC
#define OFF_HEALTH       0x544
#define OFF_MAX_HEALTH   0x548
#define OFF_PEDTYPE      0x59C
#define OFF_VEHICLE      0x590
#define OFF_SHOOT_RATE   0x71D
#define OFF_ACCURACY     0x71E
#define OFF_FIGHT_STYLE  0x735
#define OFF_FIGHT_EXTRA  0x736

#define GANG_HP          250.0f
#define PED_PIECE_HEAD   9
#define SCAN_MS          350

static const uint8_t kFightStyles[] = { 5, 6, 7, 15, 16 };
static const int     kMeleeWeps[]   = { 4, 5 }; // Faca, Taco de Baseball
// Colt45(22), SawnOff(26), Uzi(28), MP5(29), AK47(30), Tec9(32), CountryRifle(33)
static const int     kGunWeps[]     = { 22, 26, 28, 29, 30, 32, 33 };
static const int     kWepModels[]   = { 335, 336, 346, 350, 352, 353, 355, 357, 372 };

typedef void    (*ProcessControl_t)(void*);
typedef void    (*GiveWeapon_t)(void*, int, uint32_t, bool);
typedef void    (*ClearWeapons_t)(void*);
typedef void    (*SetCurrentWeapon_t)(void*, int);
typedef void    (*SetWeaponSkill_t)(void*, int, int8_t);
typedef uint8_t (*IsAlive_t)(void*);
typedef void    (*RequestModel_t)(int, int);
typedef void    (*LoadModels_t)(bool);
typedef void    (*ComputeDmgResp_t)(void*, void*, void*, bool);
typedef uint8_t (*ComputeForceDeath_t)(void*, void*, void*);
typedef void    (*ComputeDmgAnim_t)(void*, void*, bool);

static ProcessControl_t    OrigProcessControl    = nullptr;
static GiveWeapon_t        GiveWeapon            = nullptr;
static ClearWeapons_t      ClearWeapons          = nullptr;
static SetCurrentWeapon_t  SetCurrentWeapon      = nullptr;
static SetWeaponSkill_t    SetWeaponSkill        = nullptr;
static IsAlive_t           IsAlive               = nullptr;
static RequestModel_t      RequestModel          = nullptr;
static LoadModels_t        LoadAllModels         = nullptr;
static ComputeDmgResp_t    OrigComputeDmgResp    = nullptr;
static ComputeForceDeath_t OrigComputeForceDeath = nullptr;
static ComputeDmgAnim_t    OrigComputeDmgAnim    = nullptr;

static uint8_t** g_pedPool  = nullptr;
static uint32_t* g_timeMs   = nullptr;
static uint32_t  g_lastScan = 0;
static bool      g_wepLoaded = false;

struct HitCache { void* ped; int piece; };
static HitCache g_hitCache[8] = {};
static int      g_hitIdx = 0;

static bool IsGangPed(void* ped) {
    if (!ped) return false;
    int t = *(int*)((uint8_t*)ped + OFF_PEDTYPE);
    return (t >= 7 && t <= 16);
}

static void SaveLastPiece(void* ped, int piece) {
    g_hitCache[g_hitIdx] = { ped, piece };
    g_hitIdx = (g_hitIdx + 1) & 7;
}

static int GetLastPiece(void* ped) {
    for (int i = 0; i < 8; ++i) {
        if (g_hitCache[i].ped == ped) return g_hitCache[i].piece;
    }
    return 0;
}

static void PreloadWeapons() {
    if (g_wepLoaded || !RequestModel || !LoadAllModels) return;
    g_wepLoaded = true;
    for (int i = 0; i < (int)(sizeof(kWepModels) / sizeof(kWepModels[0])); ++i) {
        RequestModel(kWepModels[i], 2);
    }
    LoadAllModels(false);
}

static void UpgradeGangPed(uint8_t* ped) {
    *(uint8_t*)(ped + OFF_ACCURACY)   = 88;
    *(uint8_t*)(ped + OFF_SHOOT_RATE) = 80;
    *(uint8_t*)(ped + OFF_FIGHT_EXTRA) = 0x3F;

    if (*(float*)(ped + OFF_MAX_HEALTH) != GANG_HP) {
        *(float*)(ped + OFF_MAX_HEALTH) = GANG_HP;
        *(float*)(ped + OFF_HEALTH)     = GANG_HP;

        *(uint8_t*)(ped + OFF_FIGHT_STYLE) = kFightStyles[rand() % 5];

        if (ClearWeapons && GiveWeapon && SetCurrentWeapon) {
            int melee = kMeleeWeps[rand() % 2];
            int gun   = kGunWeps[rand() % 7];

            ClearWeapons(ped);
            GiveWeapon(ped, melee, 1, true);
            GiveWeapon(ped, gun, 400, true);

            // Hitman (2) libera duas maos para Colt45, SawnOff, Uzi e Tec9
            if (SetWeaponSkill) SetWeaponSkill(ped, gun, 2);

            if (*(void**)(ped + OFF_VEHICLE) == nullptr) {
                SetCurrentWeapon(ped, gun);
            }
        }
    }
}

static void Hook_PlayerProcessControl(void* playerPed) {
    OrigProcessControl(playerPed);
    PreloadWeapons();
    if (!g_pedPool || !*g_pedPool || !g_timeMs) return;

    uint32_t now = *g_timeMs;
    if (now - g_lastScan < SCAN_MS) return;
    g_lastScan = now;

    uint8_t* pool  = *g_pedPool;
    uint8_t* objs  = *(uint8_t**)(pool + 0);
    uint8_t* flags = *(uint8_t**)(pool + 4);
    int      size  = *(int*)(pool + 8);
    if (!objs || !flags || size <= 0) return;

    for (int i = 0; i < size; ++i) {
        if (flags[i] & 0x80) continue;
        uint8_t* ped = objs + i * PED_STRIDE;
        if (ped == (uint8_t*)playerPed) continue;
        if (IsAlive && !IsAlive(ped)) continue;
        if (IsGangPed(ped)) UpgradeGangPed(ped);
    }
}

static void Hook_ComputeDamageResponse(void* calc, void* ped, void* resp, bool bSpeak) {
    bool gang = IsGangPed(ped);
    int piece = *(int*)((uint8_t*)calc + 0x0C);

    if (gang) {
        SaveLastPiece(ped, piece);
        if (piece == PED_PIECE_HEAD) {
            *(float*)((uint8_t*)calc + 0x04) *= 2.5f; // Dano extra na cabeca
        }
    }

    OrigComputeDmgResp(calc, ped, resp, bSpeak);

    if (gang && piece == PED_PIECE_HEAD) {
        *(uint8_t*)((uint8_t*)resp + 0x09) = 0; // m_bForceDeath = false
    }
}

static uint8_t Hook_ComputeWillForceDeath(void* calc, void* ped, void* resp) {
    if (IsGangPed(ped) && *(int*)((uint8_t*)calc + 0x0C) == PED_PIECE_HEAD) {
        return 0; // Headshot nao mata instantaneamente
    }
    return OrigComputeForceDeath(calc, ped, resp);
}

static void Hook_ComputeDamageAnim(void* ev, void* ped, bool bSpeak) {
    if (IsGangPed(ped) && (!IsAlive || IsAlive(ped))) {
        if (GetLastPiece(ped) != PED_PIECE_HEAD) {
            return; // Sem animacao de ferida/hesitacao fora da cabeca
        }
    }
    OrigComputeDmgAnim(ev, ped, bSpeak);
}

extern "C" void OnModLoad() {
    void* hGTASA = (void*)aml->GetLib("libGTASA.so");
    if (!hGTASA) return;

    GiveWeapon       = (GiveWeapon_t)aml->GetSym(hGTASA, "_ZN4CPed10GiveWeaponE11eWeaponTypejb");
    ClearWeapons     = (ClearWeapons_t)aml->GetSym(hGTASA, "_ZN4CPed12ClearWeaponsEv");
    SetCurrentWeapon = (SetCurrentWeapon_t)aml->GetSym(hGTASA, "_ZN4CPed16SetCurrentWeaponE11eWeaponType");
    SetWeaponSkill   = (SetWeaponSkill_t)aml->GetSym(hGTASA, "_ZN4CPed14SetWeaponSkillE11eWeaponTypea");
    IsAlive          = (IsAlive_t)aml->GetSym(hGTASA, "_ZNK4CPed7IsAliveEv");
    RequestModel     = (RequestModel_t)aml->GetSym(hGTASA, "_ZN10CStreaming12RequestModelEii");
    LoadAllModels    = (LoadModels_t)aml->GetSym(hGTASA, "_ZN10CStreaming22LoadAllRequestedModelsEb");

    g_pedPool = (uint8_t**)aml->GetSym(hGTASA, "_ZN6CPools11ms_pPedPoolE");
    g_timeMs  = (uint32_t*)aml->GetSym(hGTASA, "_ZN6CTimer22m_snTimeInMillisecondsE");

    HOOK_SYM("_ZN10CPlayerPed14ProcessControlEv", Hook_PlayerProcessControl, OrigProcessControl);
    HOOK_SYM("_ZN28CPedDamageResponseCalculator21ComputeDamageResponseEP4CPedR18CPedDamageResponseb", Hook_ComputeDamageResponse, OrigComputeDmgResp);
    HOOK_SYM("_ZN28CPedDamageResponseCalculator21ComputeWillForceDeathEP4CPedR18CPedDamageResponse", Hook_ComputeWillForceDeath, OrigComputeForceDeath);
    HOOK_SYM("_ZN12CEventDamage17ComputeDamageAnimEP4CPedb", Hook_ComputeDamageAnim, OrigComputeDmgAnim);
}
