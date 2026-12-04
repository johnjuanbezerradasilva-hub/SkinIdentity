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
static ProvokeState g_prov
