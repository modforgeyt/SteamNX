/* SteamNX: which version of a game is taken, 32-bit or 64-bit, and the start
 * program to match (steam_app.c). Made-up appinfo; build on a desktop:
 * cc -Isource/steam -Isource test/steam_app_arch_test.c source/steam/steam_app.c source/steam/steam_settings.c source/steam/steam_file.c */
#include "steam_app.h"
#include <stdio.h>
#include <string.h>
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)
static const char both[] =
    "\"appinfo\" { \"common\" { \"name\" \"Both\" \"oslist\" \"windows\" }"
    " \"config\" { \"launch\" {"
    "  \"0\" { \"executable\" \"x64/game.exe\" \"config\" { \"oslist\" \"windows\" \"osarch\" \"64\" } }"
    "  \"1\" { \"executable\" \"x86/game.exe\" \"config\" { \"oslist\" \"windows\" \"osarch\" \"32\" } }"
    "  \"2\" { \"executable\" \"tool.exe\" \"config\" { \"oslist\" \"windows\" } } } }"
    " \"depots\" {"
    "  \"101\" { \"config\" { \"oslist\" \"windows\" } \"manifests\" { \"public\" { \"gid\" \"11\" \"size\" \"100\" } } }"
    "  \"102\" { \"config\" { \"oslist\" \"windows\" \"osarch\" \"64\" } \"manifests\" { \"public\" { \"gid\" \"12\" \"size\" \"200\" } } }"
    "  \"103\" { \"config\" { \"oslist\" \"windows\" \"osarch\" \"32\" } \"manifests\" { \"public\" { \"gid\" \"13\" \"size\" \"150\" } } } } }";
static const char only64[] =
    "\"appinfo\" { \"common\" { \"name\" \"Only64\" \"oslist\" \"windows\" }"
    " \"config\" { \"launch\" { \"0\" { \"executable\" \"game.exe\" } } }"
    " \"depots\" { \"201\" { \"config\" { \"oslist\" \"windows\" \"osarch\" \"64\" } \"manifests\" { \"public\" { \"gid\" \"21\" \"size\" \"500\" } } } } }";
static const char plain[] =
    "\"appinfo\" { \"common\" { \"name\" \"Plain\" \"oslist\" \"windows\" }"
    " \"config\" { \"launch\" { \"0\" { \"executable\" \"game.exe\" } } }"
    " \"depots\" { \"301\" { \"config\" { \"oslist\" \"windows\" } \"manifests\" { \"public\" { \"gid\" \"31\" \"size\" \"50\" } } } } }";
static int has(const struct steam_app *a, uint32_t id) {
  size_t i;
  for (i = 0; i < a->count; ++i) if (a->depots[i].id == id) return 1;
  return 0;
}
int main(void) {
  static struct steam_app a;
  steam_app_prefer32(0);
  CHECK(steam_app_parse_language(both, sizeof(both), 9, "english", &a));
  CHECK(a.arch == 64 && a.has32 && a.has64 && has(&a, 101) && has(&a, 102) && !has(&a, 103));
  CHECK(!strcmp(a.executable, "x64/game.exe"));
  CHECK(a.total_size == 300);
  steam_app_prefer32(1);
  CHECK(steam_app_parse_language(both, sizeof(both), 9, "english", &a));
  CHECK(a.arch == 32 && has(&a, 101) && !has(&a, 102) && has(&a, 103));
  CHECK(!strcmp(a.executable, "x86/game.exe"));
  CHECK(a.total_size == 250);
  /* a game installed before keeps its version on verify and update */
  CHECK(steam_app_parse_arch(both, sizeof(both), 9, "english", -1, &a) && a.arch == 64 && has(&a, 102));
  CHECK(steam_app_parse_arch(both, sizeof(both), 9, "english", 64, &a) && a.arch == 64 && !has(&a, 103));
  steam_app_prefer32(0);
  CHECK(steam_app_parse_arch(both, sizeof(both), 9, "english", 32, &a) && a.arch == 32 && has(&a, 103));
  steam_app_prefer32(1);
  CHECK(steam_app_parse_language(only64, sizeof(only64), 9, "english", &a));
  CHECK(a.arch == 64 && !a.has32 && has(&a, 201) && !strcmp(a.executable, "game.exe"));
  CHECK(steam_app_parse_language(plain, sizeof(plain), 9, "english", &a));
  CHECK(a.arch == 0 && has(&a, 301) && !strcmp(a.executable, "game.exe"));
  printf(fails ? "%d failed\n" : "all passed\n", fails);
  return fails != 0;
}
