#include <mod/amlmod.h>
#include <android/log.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

MYMOD(net.gtasa.onehitonekill, OneHitOneKill, 1.3, Gemini)

static bool g_AffectCJ = true;
static bool g_AffectNPCs = true;
static bool g_CarCrashOneHit = true;
static float g_CrashImpulseMin = 0.25f;

static void* (*FindPlayerPed)(int playerId) = nullptr;
static void* CWorld__Players = nullptr;
static void (*CPlayerInfo__KillPlayer)(void* playerInfo) = nullptr;
static void (*CPedIntelligence__ClearTasks)(void* intel, bool bFirst, bool bSecond) = nullptr;

static void LoadConfigIni()
{
    const char* paths[] = {
        "/sdcard/Android_unprotected/data/com.rockstargames.gtasa/configs/OneHitOneKill.ini",
        "/sdcard/Android/data/com.rockstargames.gtasa/configs/OneHitOneKill.ini"
    };

    FILE* f = nullptr;
    for (int i = 0; i < 2; ++i)
    {
        f = fopen(paths[i], "r");
        if (f) break;
    }

    if (!f)
    {
        __android_log_print(ANDROID_LOG_INFO, "OneHitOneKill", "INI nao encontrado, usando padrao.");
        return;
    }

    char line[256];
    while (fgets(line, sizeof(line), f))
    {
        char* p = line;
        while (*p == ' ' || *p == '\t') ++p;
        if (*p == '\0' || *p == '\n' || *p == '\r' || *p == ';' || *p == '#' || *p == '[') continue;

        char key[64] = {0};
        char val[64] = {0};
        if (sscanf(p, "%63[^= \t]%*[ \t]=%*[ \t]%63[^\r\n \t;]", key, val) == 2)
        {
            if (strcmp(key, "AffectCJ") == 0) g_AffectCJ = (atoi(val) != 0);
            else if (strcmp(key, "AffectNPCs") == 0) g_AffectNPCs = (atoi(val) != 0);
            else if (strcmp(key, "CarCrashOneHit") == 0) g_CarCrashOneHit = (atoi(val) != 0);
            else if (strcmp(key, "CrashImpulseMin") == 0) g_CrashImpulseMin = (float)atof(val);
        }
    }
    fclose(f);
}

DECL_HOOKv(ComputeDamageResponse, void* self, void* ped, void* response, bool bSpeak)
{
    ComputeDamageResponse(self, ped, response, bSpeak);
    if (!ped || !response) return;

    void* cj = FindPlayerPed ? FindPlayerPed(0) : nullptr;
    bool isCJ = (ped == cj);

    if ((isCJ && g_AffectCJ) || (!isCJ && g_AffectNPCs))
    {
        *(float*)((uintptr_t)response + 0x00) = 9999.0f; // m_fDamageHealth
        *(uint8_t*)((uintptr_t)response + 0x0D) = 1;     // m_bHealthZero
        *(float*)((uintptr_t)ped + 0x54C) = 0.0f;        // m_fArmour
    }
}

static void KillOccupant(void* ped, void* cj)
{
    if (!ped || (uintptr_t)ped < 0x10000) return;
    if ((*(uint8_t*)((uintptr_t)ped + 0x3A) & 7) != 3) return; // Garante que eh CPed

    float* health = (float*)((uintptr_t)ped + 0x544);
    if (*health <= 0.0f) return;

    if (ped == cj)
    {
        if (!g_AffectCJ) return;
        *health = 0.0f;
        *(float*)((uintptr_t)ped + 0x54C) = 0.0f;
        if (CPlayerInfo__KillPlayer && CWorld__Players)
        {
            CPlayerInfo__KillPlayer(CWorld__Players);
        }
    }
    else
    {
        if (!g_AffectNPCs) return;
        *health = 0.0f;
        *(float*)((uintptr_t)ped + 0x54C) = 0.0f;
        void* intel = *(void**)((uintptr_t)ped + 0x440);
        if (intel && (uintptr_t)intel > 0x10000 && CPedIntelligence__ClearTasks)
        {
            CPedIntelligence__ClearTasks(intel, true, true);
        }
    }
}

static void HandleVehicleCrash(void* veh, float impulse, int weapon)
{
    if (!veh || (uintptr_t)veh < 0x10000) return;
    if ((*(uint8_t*)((uintptr_t)veh + 0x3A) & 7) != 2) return; // Garante que eh CVehicle
    if (!g_CarCrashOneHit || (!g_AffectCJ && !g_AffectNPCs)) return;
    if (impulse < g_CrashImpulseMin) return;

    // Ignora disparos de armas contra o carro (22..42)
    if (weapon >= 22 && weapon <= 42) return;

    void* cj = FindPlayerPed ? FindPlayerPed(0) : nullptr;

    void* driver = *(void**)((uintptr_t)veh + 0x464);
    KillOccupant(driver, cj);

    for (int i = 0; i < 7; ++i)
    {
        void* passenger = *(void**)((uintptr_t)veh + 0x468 + 4 * i);
        if (passenger) KillOccupant(passenger, cj);
    }
}

DECL_HOOKv(CAutomobile_VehicleDamage, void* self, float impulse, uint16_t damagedPiece, void* pEntity, void* pVec1, void* pVec2, int weapon)
{
    CAutomobile_VehicleDamage(self, impulse, damagedPiece, pEntity, pVec1, pVec2, weapon);
    HandleVehicleCrash(self, impulse, weapon);
}

DECL_HOOKv(CBike_VehicleDamage, void* self, float impulse, uint16_t damagedPiece, void* pEntity, void* pVec1, void* pVec2, int weapon)
{
    CBike_VehicleDamage(self, impulse, damagedPiece, pEntity, pVec1, pVec2, weapon);
    HandleVehicleCrash(self, impulse, weapon);
}

extern "C" void OnModLoad()
{
    LoadConfigIni();

    void* lib = aml->GetLibHandle("libGTASA.so");
    if (!lib) return;

    SET_TO(FindPlayerPed, aml->GetSym(lib, "_Z13FindPlayerPedi"));
    SET_TO(CWorld__Players, aml->GetSym(lib, "_ZN6CWorld7PlayersE"));
    SET_TO(CPlayerInfo__KillPlayer, aml->GetSym(lib, "_ZN11CPlayerInfo10KillPlayerEv"));
    SET_TO(CPedIntelligence__ClearTasks, aml->GetSym(lib, "_ZN16CPedIntelligence10ClearTasksEbb"));

    uintptr_t addrDamage = aml->GetSym(lib, "_ZN28CPedDamageResponseCalculator21ComputeDamageResponseEP4CPedR18CPedDamageResponseb");
    if (addrDamage) HOOK(ComputeDamageResponse, addrDamage);

    uintptr_t addrAuto = aml->GetSym(lib, "_ZN11CAutomobile13VehicleDamageEftP7CEntityP7CVectorS3_11eWeaponType");
    if (addrAuto) HOOK(CAutomobile_VehicleDamage, addrAuto);

    uintptr_t addrBike = aml->GetSym(lib, "_ZN5CBike13VehicleDamageEftP7CEntityP7CVectorS3_11eWeaponType");
    if (addrBike) HOOK(CBike_VehicleDamage, addrBike);
}
