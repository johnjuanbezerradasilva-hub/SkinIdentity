#include <mod/amlmod.h>
#include <stdint.h>

MYMOD(local.skinidentity, SkinIdentity, 1.0, user)

#define HOOK_SYM(sym, fn, orig) \
    if (uintptr_t _a = aml->GetSym(hGTASA, sym)) \
        aml->Hook((void*)_a, (void*)(fn), (void**)&(orig))

#define PED_STRIDE       0x7CC
#define OFF_MATRIX       0x14
#define OFF_POS          0x04
#define OFF_MODEL        0x26
#define OFF_INTEL        0x484
#define OFF_PEDTYPE      0x59C
#define OFF_ACQUI        0x5A0

enum IdentityKind {
    ID_CJ   = 0,
    ID_CIV  = 1,
    ID_COP  = 2,
    ID_GANG = 3
};

enum {
    ACQ_RESPECT = 0,
    ACQ_LIKE    = 1,
    ACQ_IGNORE  = 2,
    ACQ_DISLIKE = 3,
    ACQ_HATE    = 4
};

typedef void     (*ProcessControl_t)(void*);
typedef void     (*ProcessGroup_t)(void*, void*);
typedef void     (*DisbandGroup_t)(void*);
typedef void*    (*FindPlayerPed_t)(int);
typedef void*    (*FindPlayerWanted_t)(int);
typedef void     (*SetWanted_t)(void*, int);
typedef void     (*RegCrime_t)(void*, int, float*, uint32_t, bool);
typedef void     (*AddCrimeQ_t)(void*, int, uint32_t, float*, bool, bool);
typedef uint8_t  (*IsAlive_t)(void*);
typedef uint32_t (*GetPedTypeAcq_t)(int acquiType, int pedType);
typedef void     (*SetPedTypeAcq_t)(int acquiType, int pedType, uint32_t bit);
typedef void     (*ClrPedTypeAcq_t)(int acquiType, int pedType, uint32_t bit);
typedef void     (*SetAttackWithCops_t)(int pedType, bool enable);
typedef void     (*AddAcqEvent_t)(void*, void*, int, void**);
typedef uint8_t  (*GroupPadFn_t)(void*, bool, bool);
typedef uint8_t  (*GroupPadJust_t)(void*, bool);
typedef void     (*GiveWeapon_t)(void*, int, uint32_t, bool);
typedef void     (*SetCurrentWep_t)(void*, int);
typedef void     (*RequestModel_t)(int, int);
typedef void     (*LoadModels_t)(bool);
typedef void*    (*TaskNew_t)(unsigned);
typedef void*    (*KillPedCtor_t)(void*, void*, int, uint32_t, uint32_t, uint32_t, int);
typedef void     (*SetTask_t)(void* taskMgr, void* task, int slot, bool force);
typedef void     (*HelpMsg_t)(const char*, uint16_t*, bool, bool, bool, unsigned);
typedef void     (*ComputeDmgResp_t)(void*, void*, void*, bool);

static ProcessControl_t    OrigPlayerProc        = nullptr;
static ProcessGroup_t      OrigProcessGroup      = nullptr;
static ComputeDmgResp_t    OrigComputeDmgResp    = nullptr;
static SetWanted_t         OrigSetWantedLevel    = nullptr;
static RegCrime_t          OrigRegisterCrime     = nullptr;
static AddCrimeQ_t         OrigAddCrimeToQ       = nullptr;
static AddAcqEvent_t       OrigAddAcqEvent       = nullptr;
static GroupPadFn_t        OrigGetGroupFwd       = nullptr;
static GroupPadFn_t        OrigGetGroupBack      = nullptr;
static GroupPadJust_t      OrigGroupFwdJust      = nullptr;
static GroupPadJust_t      OrigGroupBackJust     = nullptr;

static DisbandGroup_t      DisbandPlayerGroup    = nullptr;
static FindPlayerPed_t     FindPlayerPed         = nullptr;
static FindPlayerWanted_t  FindPlayerWanted      = nullptr;
static IsAlive_t           IsAlive               = nullptr;
static GetPedTypeAcq_t     GetPedTypeAcq         = nullptr;
static SetPedTypeAcq_t     SetPedTypeAcq         = nullptr;
static ClrPedTypeAcq_t     ClrPedTypeAcq         = nullptr;
static SetAttackWithCops_t SetAttackWithCops     = nullptr;
static GiveWeapon_t        GiveWeapon            = nullptr;
static SetCurrentWep_t     SetCurrentWeapon      = nullptr;
static RequestModel_t      RequestModel          = nullptr;
static LoadModels_t        LoadAllModels         = nullptr;
static TaskNew_t           TaskNew               = nullptr;
static KillPedCtor_t       KillPedCtor           = nullptr;
static SetTask_t           SetTask               = nullptr;
static HelpMsg_t           SetHelpMessage        = nullptr;

static uint8_t** g_pedPool       = nullptr;
static uint32_t* g_timeMs        = nullptr;
static uintptr_t g_procGroupBase = 0;
static uintptr_t g_joinGroupBase = 0;
static uintptr_t g_tapTargetBase = 0;

static bool     g_savedOrig = false;
static uint32_t g_origAcq[17][5];
static uint16_t g_lastModel    = 0xFFFF;
static int      g_identity     = ID_CJ;
static int      g_myGangType   = -1;
static uint32_t g_lastScanMs   = 0;

static void*    g_defendTarget = nullptr;
static bool     g_defendGun    = false;
static uint32_t g_defendUntil  = 0;
static uint32_t g_lastOrderMs  = 0;

static bool IsCopModel(uint16_t m) {
    return (m >= 280 && m <= 288) || (m >= 265 && m <= 267);
}

static int GetGangPedTypeForModel(uint16_t m) {
    switch (m) {
        case 102: case 103: case 104:
            return 7;  // Ballas
        case 105: case 106: case 107: case 4: case 5: case 86: case 269: case 270: case 271:
            return 8;  // Grove Street
        case 108: case 109: case 110:
            return 9;  // Los Santos Vagos
        case 173: case 174: case 175: case 273:
            return 10; // San Fierro Rifa
        case 121: case 122: case 123: case 49:
            return 11; // Da Nang Boys
        case 111: case 112: case 113: case 119: case 124: case 125: case 126: case 127: case 272:
            return 12; // Mafia
        case 117: case 118: case 120: case 208: case 294:
            return 13; // Triads
        case 114: case 115: case 116: case 292:
            return 14; // Varrios Los Aztecas
        default:
            return -1;
    }
}

static bool IsGangPed(void* ped) {
    if (!ped) return false;
    int pt = *(int*)((uint8_t*)ped + OFF_PEDTYPE);
    return (pt >= 7 && pt <= 16);
}

static void PatchByteIfCmpR0(uintptr_t addr, uint8_t val) {
    if (!addr) return;
    if (*(uint8_t*)(addr + 1) == 0x28) {
        aml->Write(addr, (uintptr_t)&val, 1);
    }
}

static void PatchRecruitGangType(uint8_t targetGangType) {
    if (g_procGroupBase) {
        PatchByteIfCmpR0(g_procGroupBase + 0xB4, targetGangType);
        PatchByteIfCmpR0(g_procGroupBase + 0x1B8, targetGangType);
        PatchByteIfCmpR0(g_procGroupBase + 0x320, targetGangType);
    }
    if (g_joinGroupBase) {
        PatchByteIfCmpR0(g_joinGroupBase + 0x2C, targetGangType);
    }
    if (g_tapTargetBase) {
        PatchByteIfCmpR0(g_tapTargetBase + 0x156, targetGangType);
    }
}

static void GetPedPos(uint8_t* ped, float* out) {
    uint8_t* mat = *(uint8_t**)(ped + OFF_MATRIX);
    float* p = mat ? (float*)(mat + 0x30) : (float*)(ped + OFF_POS);
    out[0] = p[0]; out[1] = p[1]; out[2] = p[2];
}

static bool IsValidPoolPed(void* ptr) {
    if (!ptr || !g_pedPool || !*g_pedPool) return false;
    uint8_t* pool  = *g_pedPool;
    uint8_t* objs  = *(uint8_t**)(pool + 0);
    uint8_t* flags = *(uint8_t**)(pool + 4);
    int      size  = *(int*)(pool + 8);
    if (!objs || !flags || size <= 0) return false;
    uintptr_t p = (uintptr_t)ptr, base = (uintptr_t)objs;
    if (p < base || p >= base + (uintptr_t)size * PED_STRIDE) return false;
    if ((p - base) % PED_STRIDE != 0) return false;
    int idx = (int)((p - base) / PED_STRIDE);
    return !(flags[idx] & 0x80);
}

static void SaveOriginalAcquaintances() {
    if (g_savedOrig || !GetPedTypeAcq) return;
    g_savedOrig = true;
    for (int pt = 0; pt <= 16; ++pt) {
        for (int acq = 0; acq < 5; ++acq) {
            g_origAcq[pt][acq] = GetPedTypeAcq(acq, pt);
        }
    }
}

static void SetTypeBit(int pedType, int acq, bool on) {
    if (on && SetPedTypeAcq) SetPedTypeAcq(acq, pedType, 1u);
    if (!on && ClrPedTypeAcq) ClrPedTypeAcq(acq, pedType, 1u);
}

static void UpdateGangCopProtection(int activeGangType) {
    if (!SetAttackWithCops) return;
    for (int pt = 7; pt <= 16; ++pt) {
        SetAttackWithCops(pt, pt == activeGangType);
    }
}

static void ApplyIdentityRules(void* playerPed) {
    if (!g_savedOrig) return;

    if (g_identity == ID_CJ) {
        for (int pt = 6; pt <= 16; ++pt) {
            for (int acq = 0; acq < 5; ++acq) {
                SetTypeBit(pt, acq, (g_origAcq[pt][acq] & 1u) != 0);
            }
        }
        UpdateGangCopProtection(8);
        PatchRecruitGangType(8);
        return;
    }

    if (g_identity == ID_CIV || g_identity == ID_COP) {
        for (int pt = 7; pt <= 16; ++pt) {
            SetTypeBit(pt, ACQ_RESPECT, false);
            SetTypeBit(pt, ACQ_LIKE,    false);
            SetTypeBit(pt, ACQ_IGNORE,  true);
            SetTypeBit(pt, ACQ_DISLIKE, false);
            SetTypeBit(pt, ACQ_HATE,    false);
        }
        if (g_identity == ID_COP) {
            SetTypeBit(6, ACQ_RESPECT, true);
            SetTypeBit(6, ACQ_LIKE,    true);
            SetTypeBit(6, ACQ_IGNORE,  false);
            SetTypeBit(6, ACQ_DISLIKE, false);
            SetTypeBit(6, ACQ_HATE,    false);
            if (FindPlayerWanted && OrigSetWantedLevel) {
                void* wanted = FindPlayerWanted(0);
                if (wanted) OrigSetWantedLevel(wanted, 0);
            }
        } else {
            for (int acq = 0; acq < 5; ++acq) {
                SetTypeBit(6, acq, (g_origAcq[6][acq] & 1u) != 0);
            }
        }
        UpdateGangCopProtection(-1);
        PatchRecruitGangType(0xFF);
        if (DisbandPlayerGroup) DisbandPlayerGroup(playerPed);
        return;
    }

    if (g_identity == ID_GANG) {
        for (int acq = 0; acq < 5; ++acq) {
            SetTypeBit(6, acq, (g_origAcq[6][acq] & 1u) != 0);
        }
        for (int pt = 7; pt <= 16; ++pt) {
            if (pt == g_myGangType) {
                SetTypeBit(pt, ACQ_RESPECT, true);
                SetTypeBit(pt, ACQ_LIKE,    true);
                SetTypeBit(pt, ACQ_IGNORE,  false);
                SetTypeBit(pt, ACQ_DISLIKE, false);
                SetTypeBit(pt, ACQ_HATE,    false);
            } else {
                SetTypeBit(pt, ACQ_RESPECT, false);
                SetTypeBit(pt, ACQ_LIKE,    false);
                SetTypeBit(pt, ACQ_IGNORE,  false);
                SetTypeBit(pt, ACQ_DISLIKE, true);
                SetTypeBit(pt, ACQ_HATE,    true);
            }
        }
        UpdateGangCopProtection(g_myGangType);
        PatchRecruitGangType((uint8_t)g_myGangType);
        if (DisbandPlayerGroup) DisbandPlayerGroup(playerPed);
    }
}

static void SyncPedAcquaintances(uint8_t* ped, int pt) {
    if (!GetPedTypeAcq) return;
    uint32_t* pedAcq = (uint32_t*)(ped + OFF_ACQUI);
    for (int acq = 0; acq < 5; ++acq) {
        if (GetPedTypeAcq(acq, pt) & 1u) pedAcq[acq] |= 1u;
        else pedAcq[acq] &= ~1u;
    }
}

static void OrderCopDefend(uint8_t* cop, void* attacker, bool useGun) {
    if (!TaskNew || !KillPedCtor || !SetTask) return;
    void* intel = *(void**)(cop + OFF_INTEL);
    if (!intel) return;
    void* taskMgr = (uint8_t*)intel + 4;

    if (GiveWeapon && SetCurrentWeapon) {
        int wep = useGun ? 22 : 3;
        int mdl = useGun ? 346 : 334;
        if (RequestModel && LoadAllModels) {
            RequestModel(mdl, 2);
            LoadAllModels(false);
        }
        GiveWeapon(cop, wep, useGun ? 200 : 1, false);
        SetCurrentWeapon(cop, wep);
    }

    void* task = TaskNew(0x48);
    if (task) {
        KillPedCtor(task, attacker, 0, 0, 0, 0, 0);
        SetTask(taskMgr, task, 3, false);
    }
}

static void Hook_SetWantedLevel(void* wanted, int level) {
    if (g_identity == ID_COP) level = 0;
    OrigSetWantedLevel(wanted, level);
}

static void Hook_RegisterCrime(void* wanted, int crimeType, float* pos, uint32_t id, bool bPoliceDontCare) {
    if (g_identity == ID_COP) return;
    OrigRegisterCrime(wanted, crimeType, pos, id, bPoliceDontCare);
}

static void Hook_AddCrimeToQ(void* wanted, int crimeType, uint32_t id, float* pos, bool bAlreadyReported, bool bPoliceDontCare) {
    if (g_identity == ID_COP) return;
    OrigAddCrimeToQ(wanted, crimeType, id, pos, bAlreadyReported, bPoliceDontCare);
}

static void Hook_AddAcquaintanceEvent(void* scanner, void* ped, int acquiType, void** target) {
    if (IsGangPed(ped) && target && FindPlayerPed && *target == FindPlayerPed(0)) {
        if (acquiType == ACQ_DISLIKE || acquiType == ACQ_HATE) {
            if (g_identity == ID_CIV || g_identity == ID_COP) return;
            if (g_identity == ID_GANG && *(int*)((uint8_t*)ped + OFF_PEDTYPE) == g_myGangType) return;
        }
    }
    OrigAddAcqEvent(scanner, ped, acquiType, target);
}

static uint8_t Hook_GetGroupFwd(void* pad, bool a, bool b) {
    if (g_identity == ID_CIV || g_identity == ID_COP) return 0;
    return OrigGetGroupFwd(pad, a, b);
}

static uint8_t Hook_GetGroupBack(void* pad, bool a, bool b) {
    if (g_identity == ID_CIV || g_identity == ID_COP) return 0;
    return OrigGetGroupBack(pad, a, b);
}

static uint8_t Hook_GroupFwdJust(void* pad, bool a) {
    if (g_identity == ID_CIV || g_identity == ID_COP) return 0;
    return OrigGroupFwdJust(pad, a);
}

static uint8_t Hook_GroupBackJust(void* pad, bool a) {
    if (g_identity == ID_CIV || g_identity == ID_COP) return 0;
    return OrigGroupBackJust(pad, a);
}

static void Hook_ProcessGroupBehaviour(void* playerPed, void* pad) {
    if (g_identity == ID_CIV || g_identity == ID_COP) return;
    OrigProcessGroup(playerPed, pad);
}

static void Hook_PlayerProcessControl(void* playerPed) {
    OrigPlayerProc(playerPed);
    if (!playerPed || !g_timeMs) return;

    SaveOriginalAcquaintances();

    uint16_t model = *(uint16_t*)((uint8_t*)playerPed + OFF_MODEL);
    if (model != g_lastModel) {
        g_lastModel = model;
        g_defendTarget = nullptr;

        if (model == 0) {
            g_identity   = ID_CJ;
            g_myGangType = -1;
            if (SetHelpMessage) SetHelpMessage("Identidade: CJ", nullptr, false, false, false, 0);
        } else if (IsCopModel(model)) {
            g_identity   = ID_COP;
            g_myGangType = -1;
            if (SetHelpMessage) SetHelpMessage("Identidade: Policial", nullptr, false, false, false, 0);
        } else if ((g_myGangType = GetGangPedTypeForModel(model)) != -1) {
            g_identity = ID_GANG;
            if (SetHelpMessage) SetHelpMessage("Identidade: Membro de Gangue", nullptr, false, false, false, 0);
        } else {
            g_identity   = ID_CIV;
            g_myGangType = -1;
            if (SetHelpMessage) SetHelpMessage("Identidade: Pedestre Comum", nullptr, false, false, false, 0);
        }
        ApplyIdentityRules(playerPed);
    }

    if (g_identity == ID_COP && FindPlayerWanted && OrigSetWantedLevel) {
        void* wanted = FindPlayerWanted(0);
        if (wanted) OrigSetWantedLevel(wanted, 0);
    }

    uint32_t now = *g_timeMs;
    if (now - g_lastScanMs < 350) return;
    g_lastScanMs = now;

    if (!g_pedPool || !*g_pedPool) return;
    uint8_t* pool  = *g_pedPool;
    uint8_t* objs  = *(uint8_t**)(pool + 0);
    uint8_t* flags = *(uint8_t**)(pool + 4);
    int      size  = *(int*)(pool + 8);
    if (!objs || !flags || size <= 0) return;

    bool defendActive = (g_identity == ID_COP && g_defendTarget && now < g_defendUntil &&
                         IsValidPoolPed(g_defendTarget) && (!IsAlive || IsAlive(g_defendTarget)));
    bool canOrderCop = defendActive && (now - g_lastOrderMs >= 2000);
    if (canOrderCop) g_lastOrderMs = now;

    float pPos[3] = {};
    GetPedPos((uint8_t*)playerPed, pPos);

    for (int i = 0; i < size; ++i) {
        if (flags[i] & 0x80) continue;
        uint8_t* ped = objs + i * PED_STRIDE;
        if (ped == (uint8_t*)playerPed) continue;
        if (IsAlive && !IsAlive(ped)) continue;

        int pt = *(int*)(ped + OFF_PEDTYPE);
        if (pt >= 6 && pt <= 16) {
            SyncPedAcquaintances(ped, pt);
        }

        if (canOrderCop && pt == 6) {
            float cPos[3] = {};
            GetPedPos(ped, cPos);
            float dx = cPos[0] - pPos[0], dy = cPos[1] - pPos[1];
            if (dx * dx + dy * dy <= 45.0f * 45.0f) {
                OrderCopDefend(ped, g_defendTarget, g_defendGun);
            }
        }
    }
}

static void Hook_ComputeDamageResponse(void* calc, void* ped, void* resp, bool bSpeak) {
    if (g_identity == ID_COP && FindPlayerPed && ped == FindPlayerPed(0)) {
        void* attacker = *(void**)((uint8_t*)calc + 0x00);
        int   wepType  = *(int*)((uint8_t*)calc + 0x0C);
        if (attacker && attacker != ped && IsValidPoolPed(attacker)) {
            g_defendTarget = attacker;
            g_defendGun    = (wepType >= 22);
            if (g_timeMs) g_defendUntil = *g_timeMs + 15000;
        }
    }
    OrigComputeDmgResp(calc, ped, resp, bSpeak);
}

extern "C" void OnModLoad() {
    void* hGTASA = (void*)aml->GetLib("libGTASA.so");
    if (!hGTASA) return;

    FindPlayerPed      = (FindPlayerPed_t)aml->GetSym(hGTASA, "_Z13FindPlayerPedi");
    FindPlayerWanted   = (FindPlayerWanted_t)aml->GetSym(hGTASA, "_Z16FindPlayerWantedi");
    IsAlive            = (IsAlive_t)aml->GetSym(hGTASA, "_ZNK4CPed7IsAliveEv");
    GetPedTypeAcq      = (GetPedTypeAcq_t)aml->GetSym(hGTASA, "_ZN8CPedType23GetPedTypeAcquaintancesEii");
    SetPedTypeAcq      = (SetPedTypeAcq_t)aml->GetSym(hGTASA, "_ZN8CPedType24SetPedTypeAsAcquaintanceEiij");
    ClrPedTypeAcq      = (ClrPedTypeAcq_t)aml->GetSym(hGTASA, "_ZN8CPedType26ClearPedTypeAsAcquaintanceEiij");
    SetAttackWithCops  = (SetAttackWithCops_t)aml->GetSym(hGTASA, "_ZN6CGangs27SetWillAttackPlayerWithCopsE8ePedTypeb");
    DisbandPlayerGroup = (DisbandGroup_t)aml->GetSym(hGTASA, "_ZN10CPlayerPed18DisbandPlayerGroupEv");
    GiveWeapon         = (GiveWeapon_t)aml->GetSym(hGTASA, "_ZN4CPed10GiveWeaponE11eWeaponTypejb");
    SetCurrentWeapon   = (SetCurrentWep_t)aml->GetSym(hGTASA, "_ZN4CPed16SetCurrentWeaponE11eWeaponType");
    RequestModel       = (RequestModel_t)aml->GetSym(hGTASA, "_ZN10CStreaming12RequestModelEii");
    LoadAllModels      = (LoadModels_t)aml->GetSym(hGTASA, "_ZN10CStreaming22LoadAllRequestedModelsEb");
    TaskNew            = (TaskNew_t)aml->GetSym(hGTASA, "_ZN5CTasknwEj");
    KillPedCtor        = (KillPedCtor_t)aml->GetSym(hGTASA, "_ZN25CTaskComplexKillPedOnFootC1EP4CPedijjji");
    SetTask            = (SetTask_t)aml->GetSym(hGTASA, "_ZN12CTaskManager7SetTaskEP5CTaskib");
    SetHelpMessage     = (HelpMsg_t)aml->GetSym(hGTASA, "_ZN4CHud14SetHelpMessageEPKcPtbbbj");

    g_pedPool = (uint8_t**)aml->GetSym(hGTASA, "_ZN6CPools11ms_pPedPoolE");
    g_timeMs  = (uint32_t*)aml->GetSym(hGTASA, "_ZN6CTimer22m_snTimeInMillisecondsE");

    uintptr_t procGrpSym = aml->GetSym(hGTASA, "_ZN10CPlayerPed21ProcessGroupBehaviourEP4CPad");
    if (procGrpSym) {
        g_procGroupBase = procGrpSym & ~1u;
        aml->Hook((void*)procGrpSym, (void*)Hook_ProcessGroupBehaviour, (void**)&OrigProcessGroup);
    }
    if (uintptr_t s = aml->GetSym(hGTASA, "_ZN10CPlayerPed23MakeThisPedJoinOurGroupEP4CPed")) g_joinGroupBase = s & ~1u;
    if (uintptr_t s = aml->GetSym(hGTASA, "_ZN10CPlayerPed17HandleTapToTargetEffb")) g_tapTargetBase = s & ~1u;

    HOOK_SYM("_ZN10CPlayerPed14ProcessControlEv", Hook_PlayerProcessControl, OrigPlayerProc);
    HOOK_SYM("_ZN28CPedDamageResponseCalculator21ComputeDamageResponseEP4CPedR18CPedDamageResponseb", Hook_ComputeDamageResponse, OrigComputeDmgResp);
    HOOK_SYM("_ZN7CWanted14SetWantedLevelEi", Hook_SetWantedLevel, OrigSetWantedLevel);
    HOOK_SYM("_ZN7CWanted13RegisterCrimeE10eCrimeTypeRK7CVectorjb", Hook_RegisterCrime, OrigRegisterCrime);
    HOOK_SYM("_ZN7CWanted11AddCrimeToQE10eCrimeTypejRK7CVectorbb", Hook_AddCrimeToQ, OrigAddCrimeToQ);
    HOOK_SYM("_ZN23CPedAcquaintanceScanner20AddAcquaintanceEventERK4CPediPS0_", Hook_AddAcquaintanceEvent, OrigAddAcqEvent);
    HOOK_SYM("_ZN4CPad22GetGroupControlForwardEbb", Hook_GetGroupFwd, OrigGetGroupFwd);
    HOOK_SYM("_ZN4CPad19GetGroupControlBackEbb", Hook_GetGroupBack, OrigGetGroupBack);
    HOOK_SYM("_ZN4CPad27GroupControlForwardJustDownEb", Hook_GroupFwdJust, OrigGroupFwdJust);
    HOOK_SYM("_ZN4CPad24GroupControlBackJustDownEb", Hook_GroupBackJust, OrigGroupBackJust);
}
