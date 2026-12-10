#include <mod/amlmod.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

MYMOD(local.onehitonekill, OneHitOneKill, 1.2, user)

static void* g_lib = nullptr;
#define SYM(var, name) *(uintptr_t*)(&var) = aml->GetSym(g_lib, name)

static const char* INI_PATH = "/sdcard/Android_unprotected/data/com.rockstargames.gtasa/configs/OneHitOneKill.ini";

static bool  g_affectCJ        = true;
static bool  g_affectNPCs      = true;
static bool  g_carCrashOneHit  = true;
static float g_crashImpulseMin = 4.0f;

static void LoadConfig()
{
    FILE* f = fopen(INI_PATH, "r");
    if(!f)
    {
        f = fopen(INI_PATH, "w");
        if(f)
        {
            fprintf(f, "[OneHitOneKill]\nAffectCJ=1\nAffectNPCs=1\nCarCrashOneHit=1\nCrashImpulseMin=4.0\n");
            fclose(f);
        }
        return;
    }

    char line[128];
    while(fgets(line, sizeof(line), f))
    {
        if(line[0] == ';' || line[0] == '#' || line[0] == '[') continue;
        int val = 0;
        float fval = 0.0f;
        if(sscanf(line, "AffectCJ=%d", &val) == 1) g_affectCJ = (val != 0);
        else if(sscanf(line, "AffectNPCs=%d", &val) == 1) g_affectNPCs = (val != 0);
        else if(sscanf(line, "CarCrashOneHit=%d", &val) == 1) g_carCrashOneHit = (val != 0);
        else if(sscanf(line, "CrashImpulseMin=%f", &fval) == 1 && fval > 0.0f) g_crashImpulseMin = fval;
    }
    fclose(f);
}

static bool ShouldAffect(void* ped)
{
    if(!ped) return false;
    int pt = *(int*)((uint8_t*)ped + 0x59C);
    if(pt == 0) return g_affectCJ;
    return g_affectNPCs;
}

static void KillVehicleOccupants(void* veh)
{
    if(!veh) return;
    uint8_t* v = (uint8_t*)veh;
    void* drv = *(void**)(v + 0x464);
    if(ShouldAffect(drv)) *(float*)((uint8_t*)drv + 0x544) = 0.0f;

    for(int i = 0; i < 8; ++i)
    {
        void* pass = *(void**)(v + 0x468 + 4 * i);
        if(ShouldAffect(pass)) *(float*)((uint8_t*)pass + 0x544) = 0.0f;
    }
}

DECL_HOOKv(ComputeDamageResponse, void* self, void* victim, void* dmgResp, bool bUnk)
{
    ComputeDamageResponse(self, victim, dmgResp, bUnk);

    if(!ShouldAffect(victim) || !dmgResp) return;
    *(float*)((uint8_t*)dmgResp + 0x00) = 9999.0f; // m_fDamageHealth
    *(uint8_t*)((uint8_t*)dmgResp + 0x0D) = 1;     // m_bHealthZero
    *(float*)((uint8_t*)victim + 0x544) = 0.0f;    // m_fHealth
}

DECL_HOOKv(Automobile_VehicleDamage, void* self, float impulse, uint16_t piece, void* inflictor, void* hitPos, void* dir, int weap)
{
    Automobile_VehicleDamage(self, impulse, piece, inflictor, hitPos, dir, weap);

    if(g_carCrashOneHit && impulse >= g_crashImpulseMin)
        KillVehicleOccupants(self);
}

DECL_HOOKv(Bike_VehicleDamage, void* self, float impulse, uint16_t piece, void* inflictor, void* hitPos, void* dir, int weap)
{
    Bike_VehicleDamage(self, impulse, piece, inflictor, hitPos, dir, weap);

    if(g_carCrashOneHit && impulse >= g_crashImpulseMin)
        KillVehicleOccupants(self);
}

extern "C" void OnModLoad()
{
    LoadConfig();

    g_lib = aml->GetLibHandle("libGTASA.so");
    if(!g_lib) return;

    HOOK(ComputeDamageResponse,    aml->GetSym(g_lib, "_ZN28CPedDamageResponseCalculator21ComputeDamageResponseEP4CPedR18CPedDamageResponseb"));
    HOOK(Automobile_VehicleDamage, aml->GetSym(g_lib, "_ZN11CAutomobile13VehicleDamageEftP7CEntityP7CVectorS3_11eWeaponType"));
    HOOK(Bike_VehicleDamage,       aml->GetSym(g_lib, "_ZN5CBike13VehicleDamageEftP7CEntityP7CVectorS3_11eWeaponType"));
}
