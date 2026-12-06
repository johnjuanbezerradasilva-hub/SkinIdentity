#include <mod/amlmod.h>
#include <mod/logger.h>
#include <stdint.h>
#include <math.h>
#include <unordered_map>

MYMOD(net.johnjuan.cjballa, CJBalla, 1.2, JohnJuan)

struct CVector { float x, y, z; };
struct CPool { uint8_t* objects; uint8_t* flags; int size; int firstFree; };

static void* g_lib = nullptr;
static void* g_vtHate = nullptr;
static void* g_vtDislike = nullptr;

static CPool** pPedPool = nullptr;
static uint32_t* pTimeMs = nullptr;
static void** pConvPed = nullptr;
static uint8_t* pConvPosOpen = nullptr;

static void* (*FindPlayerPed)(int) = nullptr;
static bool  (*IsAlive)(void*) = nullptr;
static bool  (*LineOfSightClear)(const CVector&, const CVector&, bool, bool, bool, bool, bool, bool, bool) = nullptr;
static void  (*SetAcq)(int, int, uint32_t) = nullptr;
static void  (*ClearAcq)(int, int, uint32_t) = nullptr;
static void  (*PedSay)(void*, uint16_t, uint32_t, float, uint8_t, uint8_t, uint8_t) = nullptr;
static void  (*EndConv)() = nullptr;
static void* (*TaskNew)(uint32_t) = nullptr;
static void  (*TurnFaceCtor)(void*, void*, float, float) = nullptr;
static void  (*KillPedCtor)(void*, void*, int, uint32_t, uint32_t, uint32_t, int) = nullptr;
static void  (*SetTask)(void*, void*, int, bool) = nullptr;
static void* (*FindTask)(void*, int) = nullptr;

enum ProvState { ST_NONE = 0, ST_PROVOKE = 1, ST_ATTACK = 2 };
struct RivalState { ProvState state; uint32_t startMs; uint32_t lastSayMs; };
static std::unordered_map<void*, RivalState> g_rivals;
static uint32_t g_lastApplyMs = 0;

static inline int PedType(void* p) { return *(int*)((uint8_t*)p + 0x59C); }
static inline void SetPedType(void* p, int t) { *(int*)((uint8_t*)p + 0x59C) = t; }
static inline void* Veh(void* p) { return *(void**)((uint8_t*)p + 0x590); }
static inline void* TaskMgr(void* p) {
    void* intel = *(void**)((uint8_t*)p + 0x440);
    return intel ? (void*)((uint8_t*)intel + 4) : nullptr;
}
static inline CVector Pos(void* e) {
    uint8_t* m = *(uint8_t**)((uint8_t*)e + 0x14);
    if(m) return *(CVector*)(m + 0x30);
    return *(CVector*)((uint8_t*)e + 0x04);
}
static inline float Dist2(const CVector& a, const CVector& b) {
    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return dx*dx + dy*dy + dz*dz;
}
static inline bool IsRivalGang(int t) { return t >= 8 && t <= 14; }

static void SwapBallasForRecruit(bool enable) {
    if(!pPedPool || !*pPedPool) return;
    CPool* pool = *pPedPool;
    void* player = FindPlayerPed ? FindPlayerPed(0) : nullptr;
    for(int i = 0; i < pool->size; ++i) {
        if(pool->flags[i] & 0x80) continue;
        void* ped = pool->objects + i * 0x7CC;
        if(ped == player) continue;
        int pt = PedType(ped);
        if(enable) {
            if(pt == 7) SetPedType(ped, 8);
            else if(pt == 8) SetPedType(ped, 9);
        } else {
            if(pt == 8) SetPedType(ped, 7);
            else if(pt == 9) SetPedType(ped, 8);
        }
    }
}

static void ApplyBallaIdentity() {
    if(!SetAcq || !ClearAcq) return;
    ClearAcq(7, 4, 1); ClearAcq(7, 3, 1); ClearAcq(7, 2, 1);
    SetAcq(7, 0, 1); SetAcq(7, 1, 1);

    for(int t = 8; t <= 14; ++t) {
        ClearAcq(t, 0, 1); ClearAcq(t, 1, 1); ClearAcq(t, 2, 1);
        SetAcq(t, 3, 1); SetAcq(t, 4, 1);
    }
}

DECL_HOOKv(DrawRecruitTriangleHook, void* player) {
    SwapBallasForRecruit(true);
    DrawRecruitTriangleHook(player);
    SwapBallasForRecruit(false);
}

DECL_HOOKv(ProcessGroupHook, void* player, void* pad) {
    SwapBallasForRecruit(true);
    ProcessGroupHook(player, pad);
    SwapBallasForRecruit(false);
}

DECL_HOOK(bool, AcqAffectsPedHook, void* ev, void* ped) {
    void* player = FindPlayerPed ? FindPlayerPed(0) : nullptr;
    if(ev && ped && player) {
        void* vtbl = *(void**)ev;
        void* src = *(void**)((uint8_t*)ev + 0x0C);
        if(src == player && (vtbl == g_vtHate || vtbl == g_vtDislike)) {
            int pt = PedType(ped);
            if(pt == 7) return false;
            if(IsRivalGang(pt)) {
                auto it = g_rivals.find(ped);
                if(it == g_rivals.end() || it->second.state != ST_ATTACK) return false;
            }
        }
    }
    return AcqAffectsPedHook(ev, ped);
}

DECL_HOOKv(ConvUpdateHook) {
    ConvUpdateHook();
    if(pConvPed && *pConvPed && pConvPosOpen && *pConvPosOpen == 0) {
        if(PedType(*pConvPed) == 7 && EndConv) EndConv();
    }
}

DECL_HOOKv(AbuseSpeechHook, void* self, void* ped, void* target) {
    if(ped && target == FindPlayerPed(0) && PedType(ped) == 7) return;
    AbuseSpeechHook(self, ped, target);
}

DECL_HOOKv(HassleThreatHook, void* self, void* grp, void* ped, void* target, bool b) {
    if(ped && target == FindPlayerPed(0) && PedType(ped) == 7) return;
    HassleThreatHook(self, grp, ped, target, b);
}

DECL_HOOK(void*, HasslePedFirstHook, void* self, void* ped) {
    if(ped && PedType(ped) == 7) return nullptr;
    return HasslePedFirstHook(self, ped);
}

DECL_HOOKv(PlayerControlHook, void* player) {
    PlayerControlHook(player);
    if(!player || !pPedPool || !*pPedPool || !pTimeMs || !PedSay || !TaskNew) return;

    uint32_t now = *pTimeMs;
    if(g_lastApplyMs == 0 || now - g_lastApplyMs >= 3000) {
        g_lastApplyMs = now;
        ApplyBallaIdentity();
        for(auto it = g_rivals.begin(); it != g_rivals.end();) {
            if(!IsAlive(it->first)) it = g_rivals.erase(it);
            else ++it;
        }
    }

    CVector pPos = Pos(player);
    CPool* pool = *pPedPool;

    for(int i = 0; i < pool->size; ++i) {
        if(pool->flags[i] & 0x80) continue;
        void* ped = pool->objects + i * 0x7CC;
        if(ped == player || !IsAlive(ped) || Veh(ped)) continue;

        int pt = PedType(ped);
        if(!IsRivalGang(pt)) continue;

        void* tm = TaskMgr(ped);
        if(!tm) continue;

        if(FindTask(tm, 1000) || FindTask(tm, 1002) || FindTask(tm, 1022)) {
            g_rivals[ped] = { ST_ATTACK, now, now };
            continue;
        }

        CVector rPos = Pos(ped);
        float d2 = Dist2(pPos, rPos);
        if(d2 > 256.0f) continue;

        auto it = g_rivals.find(ped);
        if(it == g_rivals.end() || it->second.state == ST_NONE) {
            CVector a = rPos; a.z += 0.6f;
            CVector b = pPos; b.z += 0.6f;
            if(LineOfSightClear(a, b, true, false, false, true, false, false, false)) {
                g_rivals[ped] = { ST_PROVOKE, now, now };
                void* t = TaskNew(0x30);
                if(t) { TurnFaceCtor(t, player, 0.5f, 0.2f); SetTask(tm, t, 3, false); }
                PedSay(ped, 47, 0, 1.0f, 1, 0, 0);
            }
        } else if(it->second.state == ST_PROVOKE) {
            if(now - it->second.lastSayMs >= 2200) {
                it->second.lastSayMs = now;
                void* t = TaskNew(0x30);
                if(t) { TurnFaceCtor(t, player, 0.5f, 0.2f); SetTask(tm, t, 3, false); }
                PedSay(ped, 47, 0, 1.0f, 1, 0, 0);
            }
            if(now - it->second.startMs >= 17000) {
                it->second.state = ST_ATTACK;
                it->second.startMs = now;
                void* t = TaskNew(0x48);
                if(t) { KillPedCtor(t, player, 0, 0, 0, 0, 0); SetTask(tm, t, 3, false); }
            }
        }
    }
}

#define SYM(var, name) *(uintptr_t*)(&var) = aml->GetSym(g_lib, name)

extern "C" void OnModLoad() {
    g_lib = aml->GetLibHandle("libGTASA.so");
    if(!g_lib) return;

    g_vtHate = (void*)(aml->GetSym(g_lib, "_ZTV25CEventAcquaintancePedHate") + 8);
    g_vtDislike = (void*)(aml->GetSym(g_lib, "_ZTV28CEventAcquaintancePedDislike") + 8);

    SYM(pPedPool, "_ZN6CPools11ms_pPedPoolE");
    SYM(pTimeMs, "_ZN6CTimer22m_snTimeInMillisecondsE");
    SYM(pConvPed, "_ZN25CPedToPlayerConversations6m_pPedE");
    SYM(pConvPosOpen, "_ZN25CPedToPlayerConversations18m_bPositiveOpeningE");
    SYM(FindPlayerPed, "_Z13FindPlayerPedi");
    SYM(IsAlive, "_ZNK4CPed7IsAliveEv");
    SYM(LineOfSightClear, "_ZN6CWorld21GetIsLineOfSightClearERK7CVectorS2_bbbbbbb");
    SYM(SetAcq, "_ZN8CPedType24SetPedTypeAsAcquaintanceEiij");
    SYM(ClearAcq, "_ZN8CPedType26ClearPedTypeAsAcquaintanceEiij");
    SYM(PedSay, "_ZN4CPed3SayEtjfhhh");
    SYM(EndConv, "_ZN25CPedToPlayerConversations15EndConversationEv");
    SYM(TaskNew, "_ZN5CTasknwEj");
    SYM(TurnFaceCtor, "_ZN35CTaskComplexTurnToFaceEntityOrCoordC1EP7CEntityff");
    SYM(KillPedCtor, "_ZN25CTaskComplexKillPedOnFootC1EP4CPedijjji");
    SYM(SetTask, "_ZN12CTaskManager7SetTaskEP5CTaskib");
    SYM(FindTask, "_ZNK12CTaskManager20FindActiveTaskByTypeEi");

    HOOKSYM(DrawRecruitTriangleHook, g_lib, "_ZNK10CPlayerPed30DrawTriangleForMouseRecruitPedEv");
    HOOKSYM(ProcessGroupHook, g_lib, "_ZN10CPlayerPed21ProcessGroupBehaviourEP4CPad");
    HOOKSYM(AcqAffectsPedHook, g_lib, "_ZNK21CEventAcquaintancePed10AffectsPedEP4CPed");
    HOOKSYM(ConvUpdateHook, g_lib, "_ZN25CPedToPlayerConversations6UpdateEv");
    HOOKSYM(AbuseSpeechHook, g_lib, "_ZN22CTaskComplexGangLeader17DoGangAbuseSpeechEP4CPedS1_");
    HOOKSYM(HassleThreatHook, g_lib, "_ZN18CGroupEventHandler27ComputeHassleThreatResponseEP9CPedGroupP4CPedS3_b");
    HOOKSYM(HasslePedFirstHook, g_lib, "_ZN18CTaskGangHasslePed18CreateFirstSubTaskEP4CPed");
    HOOKSYM(PlayerControlHook, g_lib, "_ZN10CPlayerPed14ProcessControlEv");
}
