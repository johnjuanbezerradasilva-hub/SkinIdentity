#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>
#include <stdint.h>
#include <math.h>

MYMODCFG(local.skinidentity, SkinIdentity, 1.0, user)

#define SCAN_MS      450
#define DEFEND_RANGE 35.0f
#define RIVAL_RANGE  18.0f
#define PROVOKE_MS   2200
#define MAX_PROVOKED 16

struct CVector { float x, y, z; };
typedef uint8_t (*Bool1_t)(void*);
typedef uint8_t (*Bool2_t)(void*, uint8_t);
typedef void*   (*GetPad_t)(int);
typedef int     (*GetRef_t)(void*);
typedef void    (*Acq_t)(int, int, uint32_t);
typedef void    (*Help_t)(const char*, uint16_t*, bool, bool, bool, unsigned);
typedef void    (*PedSay_t)(void*, uint16_t, uint32_t, float, uint8_t, uint8_t, uint8_t);
typedef uint8_t (*Los_t)(const CVector*, const CVector*, bool, bool, bool, bool, bool, bool, bool);
typedef void*   (*FindTask_t)(void*, int);
typedef void*   (*TaskNew_t)(unsigned);
typedef void*   (*TurnFace_t)(void*, void*, float, float);
typedef void*   (*KillPed_t)(void*, void*, int, uint32_t, uint32_t, uint32_t, int);
typedef void    (*SetTask_t)(void*, void*, int, bool);
typedef void    (*JoinGrp_t)(void*, void*);

static Bool1_t IsAlive, SprintDown, YesDown, InGroup;
static Bool2_t GetTarget;
static GetPad_t GetPad;
static GetRef_t GetPedRef;
static Acq_t SetAcq = nullptr, ClearAcq = nullptr;
static Help_t SetHelp = nullptr;
static PedSay_t PedSay = nullptr;
static Los_t LineOfSightClear = nullptr;
static FindTask_t FindActiveTask = nullptr;
static TaskNew_t TaskNew = nullptr;
static TurnFace_t TurnFaceC = nullptr;
static KillPed_t KillPedC = nullptr;
static SetTask_t SetTask = nullptr;
static JoinGrp_t JoinGroup = nullptr;
static uint32_t *g_timeMs = nullptr, g_vtHate = 0, g_vtDislike = 0;
static uint8_t** g_pedPool = nullptr;

static void* g_lastPlayer = nullptr;
static uint32_t g_lastScan = 0, g_lastHint = 0;
static int g_lastModel = -1, g_allyType = -1;
static uint32_t g_rivalMask = 0;

struct ProvokeState { int ref; uint32_t attackAt; };
static ProvokeState g_prov[MAX_PROVOKED];

static void Say(const char* txt) {
    if(!SetHelp || !txt) return;
    uint16_t w[96]; int i = 0;
    for(; txt[i] && i < 95; ++i) w[i] = (uint16_t)(uint8_t)txt[i];
    w[i] = 0; SetHelp("SKINID", w, true, false, false, 3000);
}
static void GetPos(void* e, CVector* o) {
    uint8_t* m = *(uint8_t**)((uint8_t*)e + 0x14);
    const float* p = m ? (const float*)(m + 0x30) : (const float*)((uint8_t*)e + 4);
    o->x = p[0]; o->y = p[1]; o->z = p[2];
}
static inline int PedType(void* p) { return *(int*)((uint8_t*)p + 0x59C); }
static inline uint16_t PedModel(void* p) { return *(uint16_t*)((uint8_t*)p + 0x26); }

static bool IsPoolPed(void* ptr) {
    if(!ptr || !g_pedPool || !*g_pedPool) return false;
    uint8_t *pp = *g_pedPool, *obj = *(uint8_t**)pp, *flg = *(uint8_t**)(pp + 4); int sz = *(int*)(pp + 8);
    if(!obj || !flg || sz <= 0) return false; if(sz > 140) sz = 140;
    uintptr_t p = (uintptr_t)ptr, b = (uintptr_t)obj;
    if(p < b || p >= b + (uintptr_t)sz * 0x7CC || (p - b) % 0x7CC != 0) return false;
    return !(flg[(p - b) / 0x7CC] & 0x80);
}

static ProvokeState* FindProvoke(int ref) {
    for(int i = 0; i < MAX_PROVOKED; ++i) if(g_prov[i].ref == ref) return &g_prov[i];
    for(int i = 0; i < MAX_PROVOKED; ++i) if(!g_prov[i].ref) { g_prov[i] = {ref, 0}; return &g_prov[i]; }
    g_prov[0] = {ref, 0}; return &g_prov[0];
}

static void ResetAllRelations() {
    uint32_t pMask = 1u << 0;
    for(int t = 6; t <= 16; ++t) {
        ClearAcq(t, 0, pMask); ClearAcq(t, 1, pMask);
        ClearAcq(t, 3, pMask); ClearAcq(t, 4, pMask);
    }
    SetAcq(8, 0, pMask); SetAcq(8, 1, pMask);
    SetAcq(7, 4, pMask); SetAcq(9, 4, pMask);
    for(int i = 0; i < MAX_PROVOKED; ++i) g_prov[i] = {0, 0};
}

static void ApplySkinIdentity(void* player, int mdl) {
    ResetAllRelations();
    g_allyType = -1; g_rivalMask = 0;
    uint8_t fightStyle = 4;
    const char* name = nullptr;
    uint32_t pMask = 1u << 0;

    if(mdl >= 102 && mdl <= 104)      { g_allyType = 7;  g_rivalMask = (1u<<8)|(1u<<9)|(1u<<14);  fightStyle = 7; name = "Identidade: Ballas"; }
    else if((mdl >= 105 && mdl <= 107) || mdl == 269 || mdl == 270 || mdl == 271)
                                      { g_allyType = 8;  g_rivalMask = (1u<<7)|(1u<<9);            fightStyle = 5; name = "Identidade: Grove Street"; }
    else if(mdl >= 108 && mdl <= 110) { g_allyType = 9;  g_rivalMask = (1u<<8)|(1u<<14)|(1u<<7);  fightStyle = 7; name = "Identidade: Los Santos Vagos"; }
    else if(mdl >= 173 && mdl <= 175) { g_allyType = 10; g_rivalMask = (1u<<14)|(1u<<13)|(1u<<11);fightStyle = 4; name = "Identidade: San Fierro Rifa"; }
    else if(mdl >= 121 && mdl <= 123) { g_allyType = 11; g_rivalMask = (1u<<13)|(1u<<10);         fightStyle = 6; name = "Identidade: Da Nang Boys"; }
    else if(mdl >= 124 && mdl <= 127) { g_allyType = 12; g_rivalMask = (1u<<13)|(1u<<11);         fightStyle = 5; name = "Identidade: Mafia"; }
    else if(mdl >= 117 && mdl <= 120) { g_allyType = 13; g_rivalMask = (1u<<11)|(1u<<12)|(1u<<10);fightStyle = 6; name = "Identidade: Triads"; }
    else if(mdl >= 114 && mdl <= 116) { g_allyType = 14; g_rivalMask = (1u<<9)|(1u<<7)|(1u<<10);  fightStyle = 5; name = "Identidade: Varrios Los Aztecas"; }
    else if(mdl >= 280 && mdl <= 288) { g_allyType = 6;  g_rivalMask = (1u<<7)|(1u<<8)|(1u<<9)|(1u<<14); fightStyle = 5; name = "Identidade: Forcas Policiais"; }
    else if(mdl >= 274 && mdl <= 279) { g_allyType = 17; fightStyle = 4; name = "Identidade: Servico de Emergencia"; }
    else if(mdl == 0)                 { name = "Identidade: CJ Padrao"; }

    *(uint8_t*)((uint8_t*)player + 0x71C) = fightStyle;

    if(g_allyType >= 6 && g_allyType <= 16) {
        SetAcq(g_allyType, 0, pMask);
        SetAcq(g_allyType, 1, pMask);
        for(int t = 6; t <= 16; ++t) {
            if(g_rivalMask & (1u << t)) { SetAcq(t, 3, pMask); SetAcq(t, 4, pMask); }
        }
    }
    if(name) Say(name);
}

DECL_HOOK(uint8_t, AcqEvent_AffectsPed, void* self, void* ped)
{
    if(g_lastPlayer && ped && ped != g_lastPlayer && g_allyType >= 6 && g_allyType <= 16) {
        uint32_t vt = *(uint32_t*)self;
        if((vt == g_vtHate || vt == g_vtDislike) && PedType(ped) == g_allyType) {
            if(*(void**)((uint8_t*)self + 0x0C) == g_lastPlayer) return 0;
        }
    }
    return AcqEvent_AffectsPed(self, ped);
}

DECL_HOOKv(CPed_SayHook, void* self, uint16_t phraseId, uint32_t delay, float prob, uint8_t ovr, uint8_t force, uint8_t fe)
{
    if(g_lastPlayer && self && self != g_lastPlayer && g_allyType >= 6 && g_allyType <= 16 && PedType(self) == g_allyType) {
        CVector a, b; GetPos(self, &a); GetPos(g_lastPlayer, &b);
        float dx = a.x-b.x, dy = a.y-b.y;
        if(dx*dx + dy*dy <= 144.0f && phraseId >= 35 && phraseId <= 75) return; // silencia provocacoes de aliados
    }
    CPed_SayHook(self, phraseId, delay, prob, ovr, force, fe);
}

DECL_HOOKv(ComputeDamageResponse, void* self, void* victim, void* dmgResp, bool speak)
{
    ComputeDamageResponse(self, victim, dmgResp, speak);
    if(!self || !g_lastPlayer || victim != g_lastPlayer || g_allyType < 6 || g_allyType > 16) return;
    void* atk = *(void**)self;
    if(!IsPoolPed(atk) || atk == g_lastPlayer || !IsAlive(atk) || PedType(atk) == g_allyType) return;

    uint8_t* pp = g_pedPool ? *g_pedPool : nullptr; if(!pp) return;
    uint8_t *obj = *(uint8_t**)pp, *flg = *(uint8_t**)(pp + 4); int sz = *(int*)(pp + 8);
    if(!obj || !flg || sz <= 0) return; if(sz > 140) sz = 140;

    CVector me; GetPos(g_lastPlayer, &me);
    for(int i = 0; i < sz; ++i) {
        if(flg[i] & 0x80) continue;
        uint8_t* p = obj + (size_t)i * 0x7CC;
        if(p == g_lastPlayer || p == atk || !IsAlive(p) || PedType(p) != g_allyType) continue;
        CVector q; GetPos(p, &q);
        float dx = q.x-me.x, dy = q.y-me.y, dz = q.z-me.z;
        if(dx*dx + dy*dy + dz*dz > DEFEND_RANGE * DEFEND_RANGE) continue;
        uint8_t* in = *(uint8_t**)(p + 0x440);
        void* t = TaskNew(0x90);
        if(in && t) { KillPedC(t, atk, -1, 0, 0, 0, 1); SetTask(in + 4, t, 3, false); }
    }
}

static uint8_t* FindAimedAlly(void* self) {
    uint8_t *pp = *g_pedPool, *obj = *(uint8_t**)pp, *flg = *(uint8_t**)(pp + 4); int sz = *(int*)(pp + 8);
    if(sz > 140) sz = 140;
    CVector me; GetPos(self, &me);
    uint8_t* m = *(uint8_t**)((uint8_t*)self + 0x14);
    const float* fwd = m ? (const float*)(m + 0x10) : nullptr;
    uint8_t* best = nullptr; float bd2 = 36.0f;
    for(int i = 0; i < sz; ++i) {
        if(flg[i] & 0x80) continue;
        uint8_t* p = obj + (size_t)i * 0x7CC;
        if(p == self || !IsAlive(p) || PedType(p) != g_allyType || InGroup(p)) continue;
        CVector q; GetPos(p, &q);
        float dx = q.x-me.x, dy = q.y-me.y, dz = q.z-me.z, d2 = dx*dx+dy*dy+dz*dz;
        if(d2 > bd2) continue;
        if(fwd && d2 > 1.0f && (dx*fwd[0] + dy*fwd[1]) <= 0.3f * sqrtf(d2)) continue;
        bd2 = d2; best = p;
    }
    return best;
}

DECL_HOOKv(PlayerPed_ProcessControl, void* self)
{
    PlayerPed_ProcessControl(self);
    uint32_t now = *g_timeMs;
    if(self != g_lastPlayer || now < g_lastScan) {
        g_lastPlayer = self; g_lastScan = now; g_lastModel = -1; g_allyType = -1; g_rivalMask = 0;
        return;
    }

    void* pad = GetPad(0);
    if(pad && g_allyType >= 7 && g_allyType <= 14 && g_pedPool && *g_pedPool && GetTarget(pad, false)) {
        uint8_t* ally = FindAimedAlly(self);
        if(ally) {
            if(SprintDown(pad) || YesDown(pad)) { JoinGroup(self, ally); Say("Aliado recrutado!"); }
            else if(now - g_lastHint > 3500) { Say("Aperte CORRER para recrutar aliado."); g_lastHint = now; }
        }
    }

    if(now - g_lastScan < SCAN_MS) return;
    g_lastScan = now;

    int mdl = (int)PedModel(self);
    if(mdl != g_lastModel) { g_lastModel = mdl; ApplySkinIdentity(self, mdl); }

    if(!g_pedPool || !*g_pedPool) return;
    uint8_t *pp = *g_pedPool, *obj = *(uint8_t**)pp, *flg = *(uint8_t**)(pp + 4); int sz = *(int*)(pp + 8);
    if(!obj || !flg || sz <= 0) return; if(sz > 140) sz = 140;

    CVector me; GetPos(self, &me);
    for(int i = 0; i < sz; ++i) {
        if(flg[i] & 0x80) continue;
        uint8_t* p = obj + (size_t)i * 0x7CC;
        if(p == self || !IsAlive(p)) continue;
        int pt = PedType(p);
        uint8_t* in = *(uint8_t**)(p + 0x440); if(!in) continue;

        if(pt == g_allyType) {
            uint8_t* kt = (uint8_t*)FindActiveTask(in + 4, 1000);
            if(kt && *(void**)(kt + 0x10) == self) SetTask(in + 4, nullptr, 3, false);
        } else if(g_allyType >= 6 && (g_rivalMask & (1u << pt))) {
            CVector q; GetPos(p, &q);
            float dx = q.x-me.x, dy = q.y-me.y, dz = q.z-me.z;
            if(dx*dx + dy*dy + dz*dz <= RIVAL_RANGE * RIVAL_RANGE) {
                uint8_t* kt = (uint8_t*)FindActiveTask(in + 4, 1000);
                if(!kt) {
                    CVector a = {q.x, q.y, q.z + 0.6f}, b = {me.x, me.y, me.z + 0.6f};
                    if(LineOfSightClear(&a, &b, true, false, false, true, true, false, false)) {
                        ProvokeState* ps = FindProvoke(GetPedRef(p));
                        if(!ps->attackAt) {
                            ps->attackAt = now + PROVOKE_MS;
                            void* tt = TaskNew(0x80);
                            if(tt) { TurnFaceC(tt, self, 3.5f, 0.2f); SetTask(in + 4, tt, 3, false); }
                            PedSay(p, 47, 0, 1.0f, 0, 1, 0);
                        } else if(now >= ps->attackAt) {
                            void* t = TaskNew(0x90);
                            if(t) { KillPedC(t, self, -1, 0, 0, 0, 1); SetTask(in + 4, t, 3, false); }
                        }
                    }
                }
            }
        }
    }
}

#define SYM(v, t, n) if(!(v = (t)aml->GetSym(h, n))) return
extern "C" void OnModLoad()
{
    void* h = aml->GetLibHandle("libGTASA.so"); if(!h) return;
    SYM(IsAlive, Bool1_t, "_ZNK4CPed7IsAliveEv");
    SYM(InGroup, Bool1_t, "_ZN10CPedGroups16IsInPlayersGroupEPK4CPed");
    SYM(GetPad, GetPad_t, "_ZN4CPad6GetPadEi");
    SYM(GetTarget, Bool2_t, "_ZN4CPad9GetTargetEb");
    SYM(SprintDown, Bool1_t, "_ZN4CPad14SprintJustDownEv");
    SYM(YesDown, Bool1_t, "_ZN4CPad23ConversationYesJustDownEv");
    SYM(GetPedRef, GetRef_t, "_ZN6CPools9GetPedRefEP4CPed");
    SYM(SetAcq, Acq_t, "_ZN8CPedType24SetPedTypeAsAcquaintanceEiij");
    SYM(ClearAcq, Acq_t, "_ZN8CPedType26ClearPedTypeAsAcquaintanceEiij");
    SYM(SetHelp, Help_t, "_ZN4CHud14SetHelpMessageEPKcPtbbbj");
    SYM(PedSay, PedSay_t, "_ZN4CPed3SayEtjfhhh");
    SYM(LineOfSightClear, Los_t, "_ZN6CWorld21GetIsLineOfSightClearERK7CVectorS2_bbbbbbb");
    SYM(FindActiveTask, FindTask_t, "_ZNK12CTaskManager20FindActiveTaskByTypeEi");
    SYM(TaskNew, TaskNew_t, "_ZN5CTasknwEj");
    SYM(TurnFaceC, TurnFace_t, "_ZN35CTaskComplexTurnToFaceEntityOrCoordC1EP7CEntityff");
    SYM(KillPedC, KillPed_t, "_ZN25CTaskComplexKillPedOnFootC1EP4CPedijjji");
    SYM(SetTask, SetTask_t, "_ZN12CTaskManager7SetTaskEP5CTaskib");
    SYM(JoinGroup, JoinGrp_t, "_ZN10CPlayerPed23MakeThisPedJoinOurGroupEP4CPed");
    SYM(g_timeMs, uint32_t*, "_ZN6CTimer22m_snTimeInMillisecondsE");
    SYM(g_pedPool, uint8_t**, "_ZN6CPools11ms_pPedPoolE");
    uint32_t vtH = (uint32_t)aml->GetSym(h, "_ZTV25CEventAcquaintancePedHate");
    uint32_t vtD = (uint32_t)aml->GetSym(h, "_ZTV28CEventAcquaintancePedDislike");
    if(!vtH || !vtD) return; g_vtHate = vtH + 8; g_vtDislike = vtD + 8;

    HOOKSYM(AcqEvent_AffectsPed, h, "_ZNK21CEventAcquaintancePed10AffectsPedEP4CPed");
    HOOKSYM(CPed_SayHook, h, "_ZN4CPed3SayEtjfhhh");
    HOOKSYM(ComputeDamageResponse, h, "_ZN28CPedDamageResponseCalculator21ComputeDamageResponseEP4CPedR18CPedDamageResponseb");
    HOOKSYM(PlayerPed_ProcessControl, h, "_ZN10CPlayerPed14ProcessControlEv");
}
