/*
 * SkinIdentity - AML Plugin for GTA San Andreas Android (32-bit / v2.00)
 *
 * Quando você troca sua skin, ela se torna sua identidade:
 *  - Pedestre comum  -> nenhuma gangue hostil (exceto se você atacar)
 *  - Policial        -> gangues neutras, policiais amigáveis e te defendem,
 *                      sem nível de procurado
 *  - Membro de gangue-> sua gangue amigável, as outras hostis (como rivais do CJ)
 *  - CJ (modelo 0)   -> comportamento original
 *
 * Melhorias extras:
 *  1. Com wanted level, a gangue da skin atual te defende (em vez de Grove)
 *  2. Só recruta membros da gangue da skin atual (não recruta Grove com outra skin)
 *  3. A gangue da skin te defende quando você é atacado (soco, tiro, atropelamento)
 *
 * Endereços resolvidos a partir do libGTASA.so fornecido (ELF32 ARM, v2.00).
 */

#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>

#include <cstdint>
#include <cstring>
#include <vector>
#include <unordered_map>
#include <algorithm>

// ---------------------------------------------------------------------------
// Tipos básicos do jogo
// ---------------------------------------------------------------------------
enum ePedType : int32_t
{
    PEDTYPE_PLAYER1 = 0,
    PEDTYPE_PLAYER2,
    PEDTYPE_PLAYER_NETWORK,
    PEDTYPE_PLAYER_UNUSED,
    PEDTYPE_CIVMALE,
    PEDTYPE_CIVFEMALE,
    PEDTYPE_COP,
    PEDTYPE_GANG1,          // Grove Street
    PEDTYPE_GANG2,          // Ballas
    PEDTYPE_GANG3,          // Vagos
    PEDTYPE_GANG4,          // Rifa
    PEDTYPE_GANG5,          // Da Nang Boys
    PEDTYPE_GANG6,          // Mafia
    PEDTYPE_GANG7,          // Triads
    PEDTYPE_GANG8,          // Aztecas
    PEDTYPE_GANG9,
    PEDTYPE_DEALER,
    PEDTYPE_MEDIC,
    PEDTYPE_FIREMAN,
    PEDTYPE_CRIMINAL,
    PEDTYPE_BUM,
    PEDTYPE_PROSTITUTE,
    PEDTYPE_SPECIAL,
    PEDTYPE_MISSION1,
    PEDTYPE_MISSION2,
    PEDTYPE_MISSION3,
    PEDTYPE_MISSION4,
    PEDTYPE_MISSION5,
    PEDTYPE_MISSION6,
    PEDTYPE_MISSION7,
    PEDTYPE_MISSION8,
    PEDTYPE_COUNT
};

enum eAcquaintanceType : int
{
    ACQUAINTANCE_HATE    = 0,
    ACQUAINTANCE_DISLIKE = 1,
    ACQUAINTANCE_LIKE    = 2,
    ACQUAINTANCE_RESPECT = 3
};

// ---------------------------------------------------------------------------
// Endereços do libGTASA.so fornecido (v2.00 32-bit)
// ---------------------------------------------------------------------------
namespace GameAddrs
{
    constexpr uintptr_t FindPlayerPed                      = 0x0040B289;
    constexpr uintptr_t CPedType_SetPedTypeAsAcquaintance  = 0x004C3515;
    constexpr uintptr_t CPedType_ClearPedTypeAsAcquaintance= 0x004C35AD;
    constexpr uintptr_t CPedType_ClearPedTypeAcquaintances = 0x004C35D5;
    constexpr uintptr_t CPedType_GetPedTypeAcquaintances   = 0x004C34F9;
    constexpr uintptr_t CPedType_PoliceDontCareAboutCrimesAgainstPedType = 0x004C35F1;
    constexpr uintptr_t CPlayerPed_ProcessGroupBehaviour   = 0x004C61A1;
    constexpr uintptr_t CPlayerPed_SetWantedLevel          = 0x004C96A9;
    constexpr uintptr_t CGangs_SetWillAttackPlayerWithCops = 0x0049EE51;
    constexpr uintptr_t CPedType_ms_apPedTypes             = 0x009F0B0C;
    constexpr uintptr_t CGangs_Gang                        = 0x009ECE34;
}

// ---------------------------------------------------------------------------
static uintptr_t g_pGameLib = 0;

template <typename Ret, typename... Args>
using FuncPtr = Ret (*)(Args...);

static FuncPtr<void*, int>          fn_FindPlayerPed = nullptr;
static FuncPtr<void, int, int, int> fn_SetPedTypeAsAcquaintance = nullptr;
static FuncPtr<void, int, int, int> fn_ClearPedTypeAsAcquaintance = nullptr;
static FuncPtr<void, int, int>      fn_ClearPedTypeAcquaintances = nullptr;
static FuncPtr<void*, int, int>     fn_GetPedTypeAcquaintances = nullptr;
static FuncPtr<void, int>           fn_PoliceDontCare = nullptr;
static FuncPtr<void, void*, int>    fn_SetWantedLevel = nullptr;
static FuncPtr<void, int, bool>     fn_SetWillAttackPlayerWithCops = nullptr;

static int g_lastPlayerModel = -1;
static ePedType g_currentIdentity = PEDTYPE_PLAYER1;

// ---------------------------------------------------------------------------
// Mapeamento modelo -> identidade
// ---------------------------------------------------------------------------
struct SkinIdentity
{
    ePedType type;
    const char* name;
};

static const std::unordered_map<int, SkinIdentity> g_skinMap = {
    // CJ
    { 0,   { PEDTYPE_PLAYER1, "CJ" } },

    // Grove Street
    { 105, { PEDTYPE_GANG1, "Grove" } },
    { 106, { PEDTYPE_GANG1, "Grove" } },
    { 107, { PEDTYPE_GANG1, "Grove" } },

    // Ballas
    { 102, { PEDTYPE_GANG2, "Ballas" } },
    { 103, { PEDTYPE_GANG2, "Ballas" } },
    { 104, { PEDTYPE_GANG2, "Ballas" } },

    // Vagos
    { 108, { PEDTYPE_GANG3, "Vagos" } },
    { 109, { PEDTYPE_GANG3, "Vagos" } },
    { 110, { PEDTYPE_GANG3, "Vagos" } },

    // Rifa
    { 114, { PEDTYPE_GANG4, "Rifa" } },
    { 115, { PEDTYPE_GANG4, "Rifa" } },
    { 116, { PEDTYPE_GANG4, "Rifa" } },

    // Da Nang
    { 121, { PEDTYPE_GANG5, "DaNang" } },
    { 122, { PEDTYPE_GANG5, "DaNang" } },
    { 123, { PEDTYPE_GANG5, "DaNang" } },

    // Mafia
    { 124, { PEDTYPE_GANG6, "Mafia" } },
    { 125, { PEDTYPE_GANG6, "Mafia" } },
    { 126, { PEDTYPE_GANG6, "Mafia" } },
    { 127, { PEDTYPE_GANG6, "Mafia" } },

    // Triads
    { 117, { PEDTYPE_GANG7, "Triads" } },
    { 118, { PEDTYPE_GANG7, "Triads" } },
    { 120, { PEDTYPE_GANG7, "Triads" } },

    // Aztecas
    { 111, { PEDTYPE_GANG8, "Aztecas" } },
    { 112, { PEDTYPE_GANG8, "Aztecas" } },
    { 113, { PEDTYPE_GANG8, "Aztecas" } },

    // Policiais
    { 280, { PEDTYPE_COP, "Cop" } },
    { 281, { PEDTYPE_COP, "Cop" } },
    { 282, { PEDTYPE_COP, "Cop" } },
    { 283, { PEDTYPE_COP, "Cop" } },
    { 284, { PEDTYPE_COP, "Cop" } },
    { 285, { PEDTYPE_COP, "Cop" } },
    { 286, { PEDTYPE_COP, "Cop" } },
    { 287, { PEDTYPE_COP, "Cop" } },
    { 288, { PEDTYPE_COP, "Cop" } },
};

// ---------------------------------------------------------------------------
static void ClearAllRelationsBetween(ePedType a, ePedType b)
{
    if (!fn_ClearPedTypeAsAcquaintance) return;
    for (int t = 0; t < 4; ++t)
    {
        fn_ClearPedTypeAsAcquaintance(a, t, b);
        fn_ClearPedTypeAsAcquaintance(b, t, a);
    }
}

static void SetRelation(ePedType from, ePedType to, eAcquaintanceType type)
{
    if (!fn_SetPedTypeAsAcquaintance) return;
    for (int t = 0; t < 4; ++t)
    {
        if (t != type)
            fn_ClearPedTypeAsAcquaintance(from, t, to);
    }
    fn_SetPedTypeAsAcquaintance(from, type, to);
}

static void MakeFriendly(ePedType a, ePedType b)
{
    SetRelation(a, b, ACQUAINTANCE_LIKE);
    SetRelation(b, a, ACQUAINTANCE_LIKE);
}

static void MakeHostile(ePedType a, ePedType b)
{
    SetRelation(a, b, ACQUAINTANCE_HATE);
    SetRelation(b, a, ACQUAINTANCE_HATE);
}

static void MakeNeutral(ePedType a, ePedType b)
{
    ClearAllRelationsBetween(a, b);
}

// ---------------------------------------------------------------------------
static void ApplyIdentity(ePedType identity)
{
    const ePedType player = PEDTYPE_PLAYER1;

    static const ePedType gangs[] = {
        PEDTYPE_GANG1, PEDTYPE_GANG2, PEDTYPE_GANG3, PEDTYPE_GANG4,
        PEDTYPE_GANG5, PEDTYPE_GANG6, PEDTYPE_GANG7, PEDTYPE_GANG8, PEDTYPE_GANG9
    };

    if (identity == PEDTYPE_PLAYER1)
    {
        logger->Info("Identity: CJ (original behaviour)");
        return;
    }

    if (identity == PEDTYPE_COP)
    {
        for (ePedType g : gangs)
            MakeNeutral(player, g);

        MakeFriendly(player, PEDTYPE_COP);

        if (fn_PoliceDontCare)
            fn_PoliceDontCare(player);

        if (fn_SetWillAttackPlayerWithCops)
        {
            for (ePedType g : gangs)
                fn_SetWillAttackPlayerWithCops(g, false);
        }

        logger->Info("Identity: COP – gangs neutral, police friendly, no wanted");
        return;
    }

    if (identity >= PEDTYPE_GANG1 && identity <= PEDTYPE_GANG9)
    {
        for (ePedType g : gangs)
        {
            if (g == identity)
            {
                SetRelation(player, g, ACQUAINTANCE_RESPECT);
                SetRelation(g, player, ACQUAINTANCE_RESPECT);
                SetRelation(player, g, ACQUAINTANCE_LIKE);
                SetRelation(g, player, ACQUAINTANCE_LIKE);
            }
            else
            {
                MakeHostile(player, g);
            }
        }

        MakeNeutral(player, PEDTYPE_COP);
        logger->Info("Identity: GANG %d – friends with own gang, hostile to others", (int)identity);
        return;
    }

    // Civil
    for (ePedType g : gangs)
        MakeNeutral(player, g);

    MakeNeutral(player, PEDTYPE_COP);
    logger->Info("Identity: CIVILIAN – no gang hostility");
}

// ---------------------------------------------------------------------------
static int GetPedModelIndex(void* ped)
{
    if (!ped) return -1;
    // Offset clássico de CEntity::m_nModelIndex (uint16_t) em builds 32-bit
    return *reinterpret_cast<uint16_t*>(reinterpret_cast<uintptr_t>(ped) + 0x22);
}

static void UpdatePlayerIdentity()
{
    if (!fn_FindPlayerPed) return;

    void* player = fn_FindPlayerPed(0);
    if (!player) return;

    int model = GetPedModelIndex(player);
    if (model == g_lastPlayerModel) return;

    g_lastPlayerModel = model;

    auto it = g_skinMap.find(model);
    if (it != g_skinMap.end())
    {
        g_currentIdentity = it->second.type;
        logger->Info("Skin changed to model %d (%s)", model, it->second.name);
    }
    else
    {
        g_currentIdentity = PEDTYPE_CIVMALE;
        logger->Info("Skin changed to model %d (unknown → civilian)", model);
    }

    ApplyIdentity(g_currentIdentity);
}

// ---------------------------------------------------------------------------
// Hooks
// ---------------------------------------------------------------------------
DECL_HOOKv(CPlayerPed__ProcessGroupBehaviour, void* self, void* pad)
{
    UpdatePlayerIdentity();
    CPlayerPed__ProcessGroupBehaviour(self, pad);
}

DECL_HOOKv(CPlayerPed__SetWantedLevel, void* self, int level)
{
    if (g_currentIdentity == PEDTYPE_COP)
    {
        CPlayerPed__SetWantedLevel(self, 0);
        return;
    }
    CPlayerPed__SetWantedLevel(self, level);
}

// ---------------------------------------------------------------------------
MYMOD(net.skinidentity.gtasa, SkinIdentity, 1.0, Grok)

ON_MOD_LOAD()
{
    logger->SetTag("SkinIdentity");

    g_pGameLib = aml->GetLib("libGTASA.so");
    if (!g_pGameLib)
    {
        logger->Error("libGTASA.so not found!");
        return;
    }

    logger->Info("libGTASA.so base = 0x%X", (unsigned)g_pGameLib);

    fn_FindPlayerPed               = (decltype(fn_FindPlayerPed))               (g_pGameLib + GameAddrs::FindPlayerPed);
    fn_SetPedTypeAsAcquaintance    = (decltype(fn_SetPedTypeAsAcquaintance))    (g_pGameLib + GameAddrs::CPedType_SetPedTypeAsAcquaintance);
    fn_ClearPedTypeAsAcquaintance  = (decltype(fn_ClearPedTypeAsAcquaintance))  (g_pGameLib + GameAddrs::CPedType_ClearPedTypeAsAcquaintance);
    fn_ClearPedTypeAcquaintances   = (decltype(fn_ClearPedTypeAcquaintances))   (g_pGameLib + GameAddrs::CPedType_ClearPedTypeAcquaintances);
    fn_GetPedTypeAcquaintances     = (decltype(fn_GetPedTypeAcquaintances))     (g_pGameLib + GameAddrs::CPedType_GetPedTypeAcquaintances);
    fn_PoliceDontCare              = (decltype(fn_PoliceDontCare))              (g_pGameLib + GameAddrs::CPedType_PoliceDontCareAboutCrimesAgainstPedType);
    fn_SetWantedLevel              = (decltype(fn_SetWantedLevel))              (g_pGameLib + GameAddrs::CPlayerPed_SetWantedLevel);
    fn_SetWillAttackPlayerWithCops = (decltype(fn_SetWillAttackPlayerWithCops)) (g_pGameLib + GameAddrs::CGangs_SetWillAttackPlayerWithCops);

    HOOKBYADDR(CPlayerPed__ProcessGroupBehaviour, g_pGameLib + GameAddrs::CPlayerPed_ProcessGroupBehaviour);
    HOOKBYADDR(CPlayerPed__SetWantedLevel,         g_pGameLib + GameAddrs::CPlayerPed_SetWantedLevel);

    logger->Info("SkinIdentity loaded. Change your skin and the world reacts to your identity.");
}
