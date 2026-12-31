#ifndef AUTORUN_STEAM_APP_H
#define AUTORUN_STEAM_APP_H
#include <stddef.h>
#include <stdint.h>
#define STEAM_DEPOT_LIMIT 64
struct steam_depot { uint32_t id,source_app,dlc_app;uint64_t manifest,size,languages;int windows,arch32,arch64,language,language_specific,optional,english; };
/* One Steam Auto-Cloud rule from the app's "ufs" "savefiles": the folder,
 * under one of Steam's root names, whose matching files Steam keeps. */
#define STEAM_CLOUD_RULES 16
struct steam_cloud_rule { char root[32],path[256],pattern[96];int recursive,platforms,windows,bad; };
struct steam_app { uint32_t id;char name[128],executable[256],installscript[256];int windows,language_missing,english_available,has32,has64,arch;uint64_t available_languages;struct steam_depot depots[STEAM_DEPOT_LIMIT];size_t count;uint64_t total_size;
    struct steam_cloud_rule cloud[STEAM_CLOUD_RULES];size_t cloud_count;char cloud_key[STEAM_CLOUD_RULES][16]; };
/* Streaming KeyValues visitor: public Windows depots, selected language. */
int steam_app_parse(const void *data,size_t size,uint32_t appid,struct steam_app *);
int steam_app_parse_language(const void *,size_t,uint32_t,const char *language,struct steam_app *);
/* Take a game's 32-bit Windows depots, and a launch entry for them, when it
 * has both (for an Autorun that runs 32-bit programs only). Any thread. */
void steam_app_prefer32(int on);
/* As steam_app_parse_language, with force: 0 as steam_app_prefer32 says,
 * 32 or 64 that version, -1 the 64-bit one when there is one. */
int steam_app_parse_arch(const void *,size_t,uint32_t,const char *language,int force,struct steam_app *);
int steam_app_prefers32(void);
#endif
