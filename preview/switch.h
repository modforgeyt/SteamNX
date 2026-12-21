/* Desktop preview only: a tiny stand-in for libnx so the real UI in
 * source/main.c can be drawn on a PC for screenshots. Not used on Switch. */
#pragma once
#include <SDL2/SDL.h>
#include <stdbool.h>
#include <stdint.h>
typedef uint64_t u64; typedef uint32_t u32; typedef uint8_t u8; typedef uint32_t Result;
#define R_FAILED(r) ((r) != 0)
#define R_SUCCEEDED(r) ((r) == 0)
typedef struct { u32 tcp_tx_buf_size, tcp_rx_buf_size, tcp_tx_buf_max_size, tcp_rx_buf_max_size,
                 udp_tx_buf_size, udp_rx_buf_size, sb_efficiency, num_bsd_sessions; int bsd_service_type; } SocketInitConfig;
#define BsdServiceType_Auto 0
static inline Result socketInitialize(const SocketInitConfig *c) { (void)c; return 0; }
static inline Result socketInitializeDefault(void) { return 0; }
static inline void socketExit(void) {}
typedef enum { PlServiceType_User } PlServiceType;
typedef enum { PlSharedFontType_Standard } PlSharedFontType;
typedef struct { void *address; u32 size; } PlFontData;
static inline Result plInitialize(PlServiceType t) { (void)t; return 0; }
static inline void plExit(void) {}
Result plGetSharedFontByType(PlFontData *, PlSharedFontType);
typedef struct { int unused; } PadState;
#define HidNpadStyleSet_NpadStandard 0
enum { HidNpadButton_A = 1, HidNpadButton_B = 2, HidNpadButton_X = 4, HidNpadButton_Y = 8,
       HidNpadButton_L = 16, HidNpadButton_R = 32, HidNpadButton_ZL = 64, HidNpadButton_ZR = 128,
       HidNpadButton_Plus = 256, HidNpadButton_Minus = 512, HidNpadButton_AnyUp = 1024, HidNpadButton_AnyDown = 2048,
       HidNpadButton_AnyLeft = 4096, HidNpadButton_AnyRight = 8192 };
static inline void padConfigureInput(int a, int b) { (void)a; (void)b; }
static inline void padInitializeDefault(PadState *p) { (void)p; }
static inline void padInitializeAny(PadState *p) { (void)p; }
void padUpdate(PadState *);
u64 padGetButtonsDown(PadState *);
u64 padGetButtons(PadState *);
typedef struct { int unused; } SwkbdConfig;
static inline Result swkbdCreate(SwkbdConfig *c, int n) { (void)c; (void)n; return 1; }
static inline void swkbdConfigMakePresetDefault(SwkbdConfig *c) { (void)c; }
static inline void swkbdConfigSetHeaderText(SwkbdConfig *c, const char *s) { (void)c; (void)s; }
static inline void swkbdConfigSetGuideText(SwkbdConfig *c, const char *s) { (void)c; (void)s; }
static inline void swkbdConfigSetInitialText(SwkbdConfig *c, const char *s) { (void)c; (void)s; }
static inline void swkbdConfigSetStringLenMax(SwkbdConfig *c, u32 n) { (void)c; (void)n; }
static inline Result swkbdShow(SwkbdConfig *c, char *o, size_t n) { (void)c; (void)o; (void)n; return 1; }
static inline void swkbdClose(SwkbdConfig *c) { (void)c; }
typedef enum { AppletType_Application, AppletType_SystemApplication, AppletType_LibraryApplet } AppletType;
static inline AppletType appletGetAppletType(void) { return AppletType_Application; }
bool appletMainLoop(void);
static inline bool envHasNextLoad(void) { return true; }
static inline Result envSetNextLoad(const char *a, const char *b) { (void)a; (void)b; return 0; }
typedef enum { NifmServiceType_User } NifmServiceType;
typedef enum { NifmInternetConnectionType_WiFi = 1 } NifmInternetConnectionType;
typedef enum { NifmInternetConnectionStatus_Connected = 4 } NifmInternetConnectionStatus;
static inline Result psmInitialize(void) { return 0; }
static inline void psmExit(void) {}
static inline Result psmGetBatteryChargePercentage(u32 *p) { *p = 76; return 0; }
static inline Result nifmInitialize(NifmServiceType t) { (void)t; return 0; }
static inline void nifmExit(void) {}
static inline Result nifmGetCurrentIpAddress(u32 *ip) { *ip = 0x0100007f; return 0; } /* 127.0.0.1 for the preview */
static inline Result nifmGetInternetConnectionStatus(NifmInternetConnectionType *t, u32 *s, NifmInternetConnectionStatus *st)
{ *t = NifmInternetConnectionType_WiFi; *s = 3; *st = NifmInternetConnectionStatus_Connected; return 0; }
void preview_present(SDL_Renderer *);
#define SDL_RenderPresent preview_present
