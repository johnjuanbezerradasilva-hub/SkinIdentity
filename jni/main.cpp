#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>
#include <stdint.h>

MYMODCFG(local.yourskinyourgang, YourSkinYourGang, 0.2, user)

#define OFF_MODEL 0x26
#define MAX_MODELS 20000

enum Faction
{
    FACTION_NEUTRAL = 0,
    FACTION_BALLAS,
    FACTION_GROVE,
    FACTION_VAGOS,
    FACTION_AZTECAS,
    FACTION_TRIADS,
    FACTION_DANANG,
    FACTION_MAFIA,
    FACTION_RIFA
};

static int g_lastModel = -1;
static int g_lastFaction = -1;

static bool g_debug = true;

static Faction GetFactionFromModel(int model)
{
    if(model <= 0 || model >= MAX_MODELS)
        return FACTION_NEUTRAL;

    // Ballas
    if(model >= 102 && model <= 104)
        return FACTION_BALLAS;

    // Grove Street Families
    if(model >= 105 && model <= 107)
        return FACTION_GROVE;

    // Los Santos Vagos
    if(model >= 108 && model <= 110)
        return FACTION_VAGOS;

    // Varrios Los Aztecas
    if(model >= 114 && model <= 116)
        return FACTION_AZTECAS;

    // San Fierro Triads
    if(model >= 117 && model <= 119)
        return FACTION_TRIADS;

    // Da Nang Boys
    if(model >= 121 && model <= 123)
        return FACTION_DANANG;

    // Italian Mafia
    if(model >= 124 && model <= 126)
        return FACTION_MAFIA;

    // San Fierro Rifa
    if(model >= 173 && model <= 175)
        return FACTION_RIFA;

    return FACTION_NEUTRAL;
}

static const char* GetFactionName(Faction faction)
{
    switch(faction)
    {
        case FACTION_BALLAS:
            return "Ballas";

        case FACTION_GROVE:
            return "Grove Street";

        case FACTION_VAGOS:
            return "Los Santos Vagos";

        case FACTION_AZTECAS:
            return "Aztecas";

        case FACTION_TRIADS:
            return "Triads";

        case FACTION_DANANG:
            return "Da Nang Boys";

        case FACTION_MAFIA:
            return "Mafia";

        case FACTION_RIFA:
            return "San Fierro Rifa";

        default:
            return "Neutral";
    }
}

static void UpdatePlayerFaction(void* ped)
{
    if(!ped)
        return;

    uint8_t* data = (uint8_t*)ped;

    int model = *(uint16_t*)(data + OFF_MODEL);

    if(model < 0 || model >= MAX_MODELS)
        return;

    if(model == g_lastModel)
        return;

    g_lastModel = model;

    Faction faction = GetFactionFromModel(model);

    if((int)faction == g_lastFaction)
        return;

    g_lastFaction = (int)faction;

    if(g_debug)
    {
        logger->Info(
            "[YSYG] Skin changed | Model: %d | Faction: %s",
            model,
            GetFactionName(faction)
        );
    }
}

DECL_HOOKv(PlayerPed_ProcessAnimGroups, void* self)
{
    PlayerPed_ProcessAnimGroups(self);

    UpdatePlayerFaction(self);
}

ON_MOD_LOAD()
{
    logger->SetTag("YourSkinYourGang");

    g_debug = cfg->GetBool("Debug", true);

    logger->Info("================================");
    logger->Info("Your Skin Your Gang v0.2");
    logger->Info("Initializing faction detection...");
    logger->Info("================================");

    void* h = aml->GetLibHandle("libGTASA.so");

    if(!h)
    {
        logger->Error("Could not find libGTASA.so");
        return;
    }

    void* processAnim = aml->GetSym(
        h,
        "_ZN10CPlayerPed17ProcessAnimGroupsEv"
    );

    if(!processAnim)
    {
        logger->Error("ProcessAnimGroups symbol not found!");
        return;
    }

    HOOKSYM(
        PlayerPed_ProcessAnimGroups,
        h,
        "_ZN10CPlayerPed17ProcessAnimGroupsEv"
    );

    logger->Info("Faction detection hook installed!");
    logger->Info("Civilian skins: Neutral");
    logger->Info("Your Skin Your Gang v0.2 initialized!");
}
