#include <mod/amlmod.h>
#include <mod/logger.h>
#include <stdint.h>
#include <math.h>

MYMODCFG(net.johnjuan.bumpspeech, BumpSpeech, 1.0, JohnJuan)

struct CVector { float x, y, z; };
struct CPool { uint8_t* objects; uint8_t* flags; int size; int firstFree; };

static uintptr_t g_lib = 0;
static CPool** pPedPool = nullptr;
static uint32_t* pTimeMs = nullptr;

static void* (*FindPlayerPed)(int) = nullptr;
static bool  (*IsAlive)(void*) = nullptr;
static void  (*SpeechStop)(void*) = nullptr;
static void  (*SpeechInit)(void*, void*) = nullptr;

static int g_lastModel = 0;
static bool g_playerTurn = false;
static uint32_t g_lastBumpMs = 0;
static void* g_lastBumpPed = nullptr;
static bool g_inHook = false;

static inline uint16_t ModelId(void* e) { return *(uint16_t*)((uint8_t*)e + 0x26); }
static inline int PedType(void* p) { return *(int*)((uint8_t*)p + 0x59C); }
static inline void SetPedType(void* p, int t) { *(int*)((uint8_t*)p + 0x59C) = t; }
static inline void* Veh(void* p) { return *(void**)((uint8_t*)p + 0x590); }
static inline CVector Pos(void* e) {
    uint8_t* m = *(uint8_t**)((uint8_t*)e + 0x14);
    if(m) return *(CVector*)(m + 0x30);
    return *(CVector*)((uint8_t*)e + 0x04);
}
static inline float Dist2(const CVector& a, const CVector& b) {
    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return dx*dx + dy*dy + dz*dz;
}

DECL_HOOKv(PedSayHook, void* ped, uint16_t phrase, uint32_t delay, float prob, uint8_t overSil, uint8_t forceAud, uint8_t frontEnd) {
    void* player = FindPlayerPed ? FindPlayerPed(0) : nullptr;
    if(!g_inHook && player && g_lastModel != 0 && phrase == 28 && ped && ped != player) {
        g_inHook = true;
        if(pTimeMs) g_lastBumpMs = *pTimeMs;
        g_lastBumpPed = ped;
        g_playerTurn = !g_playerTurn;

        if(g_playerTurn) {
            int oldType = PedType(player);
            SetPedType(player, 4);
            PedSayHook(player, 28, 0, 1.0f, 1, 0, 0);
            SetPedType(player, oldType);
        } else {
            PedSayHook(ped, 28, delay, 1.0f, 1, forceAud, frontEnd);
        }
        g_inHook = false;
        return;
    }
    PedSayHook(ped, phrase, delay, prob, overSil, forceAud, frontEnd);
}

static void SyncPlayerVoice(void* player, int model) {
    void* speech = (uint8_t*)player + 0x298;
    if(SpeechStop) SpeechStop(speech);
    if(!SpeechInit) return;

    int oldType = PedType(player);
    if(model != 0) SetPedType(player, 4); // Forca carregar a voz do NPC da skin
    SpeechInit(speech, player);
    SetPedType(player, oldType);
}

DECL_HOOKv(PlayerControlHook, void* player) {
    PlayerControlHook(player);
    if(!player || !pPedPool || !*pPedPool || !pTimeMs) return;

    int model = ModelId(player);
    if(model != g_lastModel) {
        g_lastModel = model;
        g_playerTurn = false;
        SyncPlayerVoice(player, model);
    }

    if(g_lastModel == 0 || Veh(player) || !IsAlive(player)) return;

    uint32_t now = *pTimeMs;
    if(now - g_lastBumpMs < 1400) return;

    CVector pPos = Pos(player);
    CPool* pool = *pPedPool;
    for(int i = 0; i < pool->size; ++i) {
        if(pool->flags[i] & 0x80) continue;
        void* ped = pool->objects + i * 0x7CC;
        if(ped == player || !IsAlive(ped) || Veh(ped)) continue;

        float d2 = Dist2(pPos, Pos(ped));
        if(d2 < 0.72f && (ped != g_lastBumpPed || now - g_lastBumpMs >= 2500)) {
            g_lastBumpMs = now;
            g_lastBumpPed = ped;
            g_playerTurn = !g_playerTurn;

            g_inHook = true;
            if(g_playerTurn) {
                int oldType = PedType(player);
                SetPedType(player, 4);
                PedSayHook(player, 28, 0, 1.0f, 1, 0, 0);
                SetPedType(player, oldType);
            } else {
                PedSayHook(ped, 28, 0, 1.0f, 1, 0, 0);
            }
            g_inHook = false;
            break;
        }
    }
}

#define SYM(var, name) *(void**)(&var) = aml->GetSym(g_lib, name)

extern "C" void OnModLoad() {
    g_lib = aml->GetLibHandle("libGTASA.so");
    if(!g_lib) return;

    SYM(pPedPool, "_ZN6CPools11ms_pPedPoolE");
    SYM(pTimeMs, "_ZN6CTimer22m_snTimeInMillisecondsE");
    SYM(FindPlayerPed, "_Z13FindPlayerPedi");
    SYM(IsAlive, "_ZNK4CPed7IsAliveEv");
    SYM(SpeechStop, "_ZN23CAEPedSpeechAudioEntity17StopCurrentSpeechEv");
    SYM(SpeechInit, "_ZN23CAEPedSpeechAudioEntity10InitialiseEP7CEntity");

    HOOKSYM(PedSayHook, g_lib, "_ZN4CPed3SayEtjfhhh");
    HOOKSYM(PlayerControlHook, g_lib, "_ZN10CPlayerPed14ProcessControlEv");
}
