#include <mod/amlmod.h>
#include <mod/logger.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

MYMOD(net.johnjuan.npcpossession32, NPCPossession32, 1.0, JohnJuan)

struct CVector { float x, y, z; };
struct Vec2 { float x, y; };
struct CPool { uint8_t* objects; uint8_t* flags; int size; int firstFree; };

static void* g_lib = nullptr;
static void* g_vtPlayerPed = nullptr;
static void* g_vtCivPed = nullptr;
static void* g_vtHate = nullptr;
static void* g_vtDislike = nullptr;

static void** pPlayers = nullptr;
static CPool** pPedPool = nullptr;
static CPool** pVehPool = nullptr;
static uint32_t* pTimeMs = nullptr;
static uint8_t* pRadarTrace = nullptr;

static void* (*FindPlayerPed)(int) = nullptr;
static bool  (*IsAlive)(void*) = nullptr;
static void* (*GetPad)(int) = nullptr;
static int   (*ScreenW)() = nullptr;
static int   (*ScreenH)() = nullptr;
static bool  (*IsTouchDown)(int) = nullptr;
static Vec2  (*GetTouchPos)(int) = nullptr;
static void  (*DrawHelpIcon)(const char*, float, float, float, int) = nullptr;
static void  (*SetHelpMsg)(const char*, uint16_t*, bool, bool, bool, uint32_t) = nullptr;
static void  (*SetAcq)(int, int, uint32_t) = nullptr;
static void  (*ClearAcq)(int, int, uint32_t) = nullptr;
static void* (*TaskNew)(uint32_t) = nullptr;
static void  (*SetTask)(void*, void*, int, bool) = nullptr;
static void* (*FindTask)(void*, int) = nullptr;
static void  (*EnterCarCtor)(void*, void*) = nullptr;
static void  (*DriveToCtor)(void*, void*, const CVector&, float, int, int, float, int) = nullptr;
static void  (*LeaveCarCtor)(void*, void*, int, int, bool, bool) = nullptr;
static void  (*KillPedCtor)(void*, void*, int, uint32_t, uint32_t, uint32_t, int) = nullptr;
static void  (*GoToCtor)(void*, int, const CVector&, float, float, bool, bool) = nullptr;
static void  (*JumpCtor)(void*, bool) = nullptr;

static void* g_realCJ = nullptr;
static void* g_possessed = nullptr;
static void* g_npcOrigVtbl = nullptr;
static int   g_npcOrigType = 4;
static void* g_npcOrigPlayerData = nullptr;
static uint8_t g_npcExtraBak[0x34] = {};

static bool g_autoCJ = false;
static bool g_touchWasDown = false;
static bool g_wantPossess = false;
static bool g_wantAutoCJ = false;
static uint32_t g_lastAutoMs = 0;
static uint32_t g_lastJumpMs = 0;
static CVector g_cjLastPos = {0, 0, 0};

static inline int PedType(void* p) { return *(int*)((uint8_t*)p + 0x59C); }
static inline void SetPedType(void* p, int t) { *(int*)((uint8_t*)p + 0x59C) = t; }
static inline void* Veh(void* p) { return *(void**)((uint8_t*)p + 0x590); }
static inline float Health(void* p) { return *(float*)((uint8_t*)p + 0x544); }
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

static void ApplyFactionForType(int origType) {
    if(!SetAcq || !ClearAcq) return;
    if(origType == -1) { // CJ padrao (Grove)
        ClearAcq(8, 4, 1); ClearAcq(8, 3, 1); SetAcq(8, 0, 1); SetAcq(8, 1, 1);
        for(int t : {7, 9, 10, 11, 12, 13, 14}) {
            ClearAcq(t, 0, 1); ClearAcq(t, 1, 1); SetAcq(t, 3, 1); SetAcq(t, 4, 1);
        }
        ClearAcq(6, 4, 1); ClearAcq(6, 3, 1);
        return;
    }
    for(int t = 6; t <= 14; ++t) {
        if(t == origType) {
            ClearAcq(t, 4, 1); ClearAcq(t, 3, 1); ClearAcq(t, 2, 1);
            SetAcq(t, 0, 1); SetAcq(t, 1, 1);
        } else if(origType >= 7 && origType <= 14 && t >= 7) {
            ClearAcq(t, 0, 1); ClearAcq(t, 1, 1); ClearAcq(t, 2, 1);
            SetAcq(t, 3, 1); SetAcq(t, 4, 1);
        } else {
            ClearAcq(t, 4, 1); ClearAcq(t, 3, 1);
        }
    }
}

static void RestoreToCJ() {
    if(!g_possessed || !g_realCJ || !pPlayers) return;

    void* npc = g_possessed;
    *(void**)npc = g_npcOrigVtbl;
    SetPedType(npc, g_npcOrigType);
    *(void**)((uint8_t*)npc + 0x444) = g_npcOrigPlayerData;
    memcpy((uint8_t*)npc + 0x798, g_npcExtraBak, sizeof(g_npcExtraBak));

    *(void**)g_realCJ = g_vtPlayerPed;
    SetPedType(g_realCJ, 0);
    *pPlayers = g_realCJ;

    g_possessed = nullptr;
    g_npcOrigVtbl = nullptr;
    g_autoCJ = false;
    ApplyFactionForType(-1);
    if(SetHelpMsg) SetHelpMsg("Controle restaurado para CJ", nullptr, true, false, false, 0);
}

static void PossessNPC(void* npc) {
    if(!npc || !pPlayers || npc == g_realCJ) return;
    if(g_possessed) RestoreToCJ();

    g_realCJ = *pPlayers;
    g_possessed = npc;
    g_npcOrigVtbl = *(void**)npc;
    g_npcOrigType = PedType(npc);
    g_npcOrigPlayerData = *(void**)((uint8_t*)npc + 0x444);
    memcpy(g_npcExtraBak, (uint8_t*)npc + 0x798, sizeof(g_npcExtraBak));

    // Copia CPlayerData e campos extras de CPlayerPed para evitar crash ao correr/atirar
    *(void**)((uint8_t*)npc + 0x444) = *(void**)((uint8_t*)g_realCJ + 0x444);
    memcpy((uint8_t*)npc + 0x798, (uint8_t*)g_realCJ + 0x798, sizeof(g_npcExtraBak));
    *(void**)npc = g_vtPlayerPed;
    SetPedType(npc, 0);

    // CJ real fica no mundo como Ped autonomo
    *(void**)g_realCJ = g_vtCivPed;
    SetPedType(g_realCJ, 8);
    *pPlayers = npc;

    ApplyFactionForType(g_npcOrigType);
    if(SetHelpMsg) SetHelpMsg("NPC possuido!", nullptr, true, false, false, 0);
}

static void* FindNearestNPC(void* self, float maxDist) {
    if(!pPedPool || !*pPedPool) return nullptr;
    CPool* pool = *pPedPool;
    CVector sp = Pos(self);
    void* best = nullptr;
    float bestD2 = maxDist * maxDist;
    for(int i = 0; i < pool->size; ++i) {
        if(pool->flags[i] & 0x80) continue;
        void* p = pool->objects + i * 0x7CC;
        if(p == self || p == g_realCJ || !IsAlive(p) || Veh(p)) continue;
        float d2 = Dist2(sp, Pos(p));
        if(d2 < bestD2) { bestD2 = d2; best = p; }
    }
    return best;
}

static void UpdateAutoCJ(uint32_t now) {
    if(!g_autoCJ || !g_possessed || !g_realCJ || !IsAlive(g_realCJ)) return;
    if(now - g_lastAutoMs < 600) return;
    g_lastAutoMs = now;

    void* tm = TaskMgr(g_realCJ);
    if(!tm || !pRadarTrace) return;

    CVector cpos = Pos(g_realCJ);
    // 1. Checa inimigo atacando o CJ
    if(pPedPool && *pPedPool) {
        CPool* pp = *pPedPool;
        for(int i = 0; i < pp->size; ++i) {
            if(pp->flags[i] & 0x80) continue;
            void* e = pp->objects + i * 0x7CC;
            if(e == g_realCJ || e == g_possessed || !IsAlive(e)) continue;
            void* etm = TaskMgr(e);
            if(etm && (FindTask(etm, 1000) || FindTask(etm, 1002)) && Dist2(cpos, Pos(e)) < 625.0f) {
                if(!FindTask(tm, 1000) && !FindTask(tm, 1002)) {
                    void* t = TaskNew(0x48);
                    if(t) { KillPedCtor(t, e, 0, 0, 0, 0, 0); SetTask(tm, t, 3, false); }
                }
                return;
            }
        }
    }

    // 2. Procura marcador de missao ativo no radar
    bool hasBlip = false;
    CVector dst = {0, 0, 0};
    for(int i = 0; i < 250; ++i) {
        uint8_t* tr = pRadarTrace + i * 0x28;
        uint8_t spr = *(tr + 0x24);
        uint8_t disp = *(tr + 0x25);
        uint8_t btype = *(tr + 0x26);
        if(btype != 0 && disp != 0 && spr != 41) {
            CVector p = *(CVector*)(tr + 0x08);
            if(p.x != 0.0f || p.y != 0.0f) { dst = p; hasBlip = true; break; }
        }
    }
    if(!hasBlip) return;

    float d2 = Dist2(cpos, dst);
    void* car = Veh(g_realCJ);

    if(d2 > 1600.0f) { // > 40m: rouba carro e dirige
        if(!car && pVehPool && *pVehPool && !FindTask(tm, 700)) {
            CPool* vp = *pVehPool;
            void* bestCar = nullptr;
            float bestD2 = 1225.0f;
            for(int i = 0; i < vp->size; ++i) {
                if(vp->flags[i] & 0x80) continue;
                void* v = vp->objects + i * 0xA2C;
                float vd2 = Dist2(cpos, Pos(v));
                if(vd2 < bestD2) { bestD2 = vd2; bestCar = v; }
            }
            if(bestCar) {
                void* t = TaskNew(0x28);
                if(t) { EnterCarCtor(t, bestCar); SetTask(tm, t, 3, false); }
            }
        } else if(car) {
            void* t = TaskNew(0x40);
            if(t) { DriveToCtor(t, car, dst, 26.0f, 0, -1, 8.0f, 0); SetTask(tm, t, 3, false); }
        }
    } else if(d2 <= 144.0f && car) { // Chegou: sai do carro
        void* t = TaskNew(0x28);
        if(t) { LeaveCarCtor(t, car, 0, 0, true, false); SetTask(tm, t, 3, false); }
    } else if(!car) {
        if(Dist2(cpos, g_cjLastPos) < 0.04f && now - g_lastJumpMs > 1800) {
            g_lastJumpMs = now;
            void* t = TaskNew(0x20);
            if(t) { JumpCtor(t, false); SetTask(tm, t, 3, false); }
        } else {
            void* t = TaskNew(0x38);
            if(t) { GoToCtor(t, 4, dst, 1.5f, 1.0f, false, false); SetTask(tm, t, 3, false); }
        }
    }
    g_cjLastPos = cpos;
}

DECL_HOOKv(DrawAllHook, bool b) {
    DrawAllHook(b);
    if(!pPlayers || !*pPlayers || !ScreenW || !ScreenH || !DrawHelpIcon) return;

    void* player = *pPlayers;
    float W = (float)ScreenW(), H = (float)ScreenH();
    float bx = W * 0.86f, by = H * 0.36f;
    float px = W * 0.86f, py = H * 0.52f;

    bool showPossess = (g_possessed != nullptr) || (FindNearestNPC(player, 5.0f) != nullptr);
    bool showPlus = (g_possessed != nullptr && g_realCJ && IsAlive(g_realCJ) && Dist2(Pos(player), Pos(g_realCJ)) <= 25.0f);

    if(showPossess) DrawHelpIcon("hud_swapgun", bx, by, 1.15f, 225);
    if(showPlus) DrawHelpIcon("hud_plus", px, py, 1.15f, g_autoCJ ? 255 : 160);

    bool downNow = false;
    for(int f = 0; f < 3; ++f) {
        if(IsTouchDown && IsTouchDown(f)) {
            downNow = true;
            if(!g_touchWasDown && GetTouchPos) {
                Vec2 tp = GetTouchPos(f);
                if(showPossess && fabsf(tp.x - bx) < 55.0f && fabsf(tp.y - by) < 55.0f) g_wantPossess = true;
                else if(showPlus && fabsf(tp.x - px) < 55.0f && fabsf(tp.y - py) < 55.0f) g_wantAutoCJ = true;
            }
            break;
        }
    }
    g_touchWasDown = downNow;
}

DECL_HOOKv(DrawRecruitTriangleHook, void* player) {
    int oldT = g_realCJ ? PedType(g_realCJ) : 0;
    if(g_possessed && g_realCJ) SetPedType(g_realCJ, 8);
    DrawRecruitTriangleHook(player);
    if(g_possessed && g_realCJ) SetPedType(g_realCJ, oldT);
}

DECL_HOOKv(ProcessGroupHook, void* player, void* pad) {
    int oldT = g_realCJ ? PedType(g_realCJ) : 0;
    if(g_possessed && g_realCJ) SetPedType(g_realCJ, 8);
    ProcessGroupHook(player, pad);
    if(g_possessed && g_realCJ) SetPedType(g_realCJ, oldT);
}

DECL_HOOK(bool, AcqAffectsPedHook, void* ev, void* ped) {
    if(ev && ped && g_possessed) {
        void* vtbl = *(void**)ev;
        void* src = *(void**)((uint8_t*)ev + 0x0C);
        if(vtbl == g_vtHate || vtbl == g_vtDislike) {
            if(ped == g_realCJ && src == g_possessed) return false;
            if(src == g_possessed && PedType(ped) == g_npcOrigType) return false;
        }
    }
    return AcqAffectsPedHook(ev, ped);
}

DECL_HOOKv(KillPlayerHook, void* info) {
    if(g_possessed) { RestoreToCJ(); return; }
    KillPlayerHook(info);
}

DECL_HOOKv(BeforeSaveHook) {
    if(g_possessed) RestoreToCJ();
    BeforeSaveHook();
}

DECL_HOOK(bool, GenericSaveHook, int slot) {
    if(g_possessed) RestoreToCJ();
    return GenericSaveHook(slot);
}

DECL_HOOKv(PlayerControlHook, void* player) {
    if(g_possessed && (!IsAlive(g_possessed) || Health(g_possessed) <= 0.0f)) {
        RestoreToCJ();
        player = *pPlayers;
    }

    PlayerControlHook(player);
    if(!player || !pTimeMs) return;

    if(g_wantPossess) {
        g_wantPossess = false;
        if(!g_possessed) {
            void* npc = FindNearestNPC(player, 5.0f);
            if(npc) PossessNPC(npc);
        } else {
            void* other = FindNearestNPC(player, 3.5f);
            if(other) PossessNPC(other);
            else RestoreToCJ();
        }
    }

    if(g_wantAutoCJ) {
        g_wantAutoCJ = false;
        g_autoCJ = !g_autoCJ;
        if(SetHelpMsg) SetHelpMsg(g_autoCJ ? "CJ Autonomo: ATIVADO" : "CJ Autonomo: DESATIVADO", nullptr, true, false, false, 0);
    }

    UpdateAutoCJ(*pTimeMs);
}

#define SYM(var, name) *(uintptr_t*)(&var) = aml->GetSym(g_lib, name)

extern "C" void OnModLoad() {
    g_lib = aml->GetLibHandle("libGTASA.so");
    if(!g_lib) return;

    g_vtPlayerPed = (void*)(aml->GetSym(g_lib, "_ZTV10CPlayerPed") + 8);
    g_vtCivPed = (void*)(aml->GetSym(g_lib, "_ZTV12CCivilianPed") + 8);
    g_vtHate = (void*)(aml->GetSym(g_lib, "_ZTV25CEventAcquaintancePedHate") + 8);
    g_vtDislike = (void*)(aml->GetSym(g_lib, "_ZTV28CEventAcquaintancePedDislike") + 8);

    SYM(pPlayers, "_ZN6CWorld7PlayersE");
    SYM(pPedPool, "_ZN6CPools11ms_pPedPoolE");
    SYM(pVehPool, "_ZN6CPools15ms_pVehiclePoolE");
    SYM(pTimeMs, "_ZN6CTimer22m_snTimeInMillisecondsE");
    SYM(pRadarTrace, "_ZN6CRadar13ms_RadarTraceE");

    SYM(FindPlayerPed, "_Z13FindPlayerPedi");
    SYM(IsAlive, "_ZNK4CPed7IsAliveEv");
    SYM(GetPad, "_ZN4CPad6GetPadEi");
    SYM(ScreenW, "_Z17OS_ScreenGetWidthv");
    SYM(ScreenH, "_Z18OS_ScreenGetHeightv");
    SYM(IsTouchDown, "_ZN15CTouchInterface11IsTouchDownEi");
    SYM(GetTouchPos, "_ZN15CTouchInterface16GetTouchPositionEi");
    SYM(DrawHelpIcon, "_ZN15CTouchInterface12DrawHelpIconEPKcfffi");
    SYM(SetHelpMsg, "_ZN4CHud14SetHelpMessageEPKcPtbbbj");
    SYM(SetAcq, "_ZN8CPedType24SetPedTypeAsAcquaintanceEiij");
    SYM(ClearAcq, "_ZN8CPedType26ClearPedTypeAsAcquaintanceEiij");
    SYM(TaskNew, "_ZN5CTasknwEj");
    SYM(SetTask, "_ZN12CTaskManager7SetTaskEP5CTaskib");
    SYM(FindTask, "_ZNK12CTaskManager20FindActiveTaskByTypeEi");
    SYM(EnterCarCtor, "_ZN28CTaskComplexEnterCarAsDriverC1EP8CVehicle");
    SYM(DriveToCtor, "_ZN24CTaskComplexDriveToPointC1EP8CVehicleRK7CVectorfiifi");
    SYM(LeaveCarCtor, "_ZN20CTaskComplexLeaveCarC1EP8CVehicleiibb");
    SYM(KillPedCtor, "_ZN25CTaskComplexKillPedOnFootC1EP4CPedijjji");
    SYM(GoToCtor, "_ZN34CTaskComplexGoToPointAndStandStillC1EiRK7CVectorffbb");
    SYM(JumpCtor, "_ZN15CTaskSimpleJumpC1Eb");

    HOOKSYM(DrawAllHook, g_lib, "_ZN15CTouchInterface7DrawAllEb");
    HOOKSYM(DrawRecruitTriangleHook, g_lib, "_ZNK10CPlayerPed30DrawTriangleForMouseRecruitPedEv");
    HOOKSYM(ProcessGroupHook, g_lib, "_ZN10CPlayerPed21ProcessGroupBehaviourEP4CPad");
    HOOKSYM(AcqAffectsPedHook, g_lib, "_ZNK21CEventAcquaintancePed10AffectsPedEP4CPed");
    HOOKSYM(KillPlayerHook, g_lib, "_ZN11CPlayerInfo10KillPlayerEv");
    HOOKSYM(BeforeSaveHook, g_lib, "_ZN19CGenericGameStorage29DoGameSpecificStuffBeforeSaveEv");
    HOOKSYM(GenericSaveHook, g_lib, "_ZN19CGenericGameStorage11GenericSaveEi");
    HOOKSYM(PlayerControlHook, g_lib, "_ZN10CPlayerPed14ProcessControlEv");
}
