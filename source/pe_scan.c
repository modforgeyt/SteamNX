/* SteamNX - reads a Windows program's import table.
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1.
 *
 * Only the headers, the section table and the import names are read, each
 * bounds-checked against the file, so a damaged or hostile .exe can't make
 * this read outside what it loaded. */
#include "pe_scan.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define MAX_SECTIONS 96
#define MAX_DESCRIPTORS 4096

struct section { uint32_t va, vsize, raw, rawsize; };
struct pe { FILE *f; long size; int nsec; struct section sec[MAX_SECTIONS]; uint64_t image_base; };

static uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t u32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static int read_at(struct pe *pe, uint32_t off, void *buf, size_t n)
{
    if ((uint64_t)off + n > (uint64_t)pe->size) return 0;
    return !fseek(pe->f, (long)off, SEEK_SET) && fread(buf, 1, n, pe->f) == n;
}

/* File offset of an RVA, or 0 if no section holds it. */
static uint32_t rva_off(const struct pe *pe, uint32_t rva)
{
    int i;
    for (i = 0; i < pe->nsec; ++i) {
        const struct section *s = pe->sec + i;
        uint32_t span = s->vsize > s->rawsize ? s->vsize : s->rawsize;
        if (rva >= s->va && rva - s->va < span) {
            if (rva - s->va >= s->rawsize) return 0;
            return s->raw + (rva - s->va);
        }
    }
    return 0;
}

static int is_steam_api(struct pe *pe, uint32_t name_rva)
{
    char name[32];
    uint32_t off = rva_off(pe, name_rva);
    size_t n = sizeof(name) - 1;
    if (!off) return 0;
    if ((uint64_t)off + n > (uint64_t)pe->size) n = (size_t)(pe->size - off);
    if (!read_at(pe, off, name, n)) return 0;
    name[n] = 0;
    return !strcasecmp(name, "steam_api.dll") || !strcasecmp(name, "steam_api64.dll");
}

static int scan_imports(struct pe *pe, uint32_t rva)
{
    uint8_t d[20];
    uint32_t off = rva ? rva_off(pe, rva) : 0;
    int i;
    if (!off) return 0;
    for (i = 0; i < MAX_DESCRIPTORS; ++i, off += 20) {
        static const uint8_t zero[20];
        if (!read_at(pe, off, d, 20) || !memcmp(d, zero, 20)) return 0;
        if (is_steam_api(pe, u32(d + 12))) return 1;
    }
    return 0;
}

static int scan_delay(struct pe *pe, uint32_t rva)
{
    uint8_t d[32];
    uint32_t off = rva ? rva_off(pe, rva) : 0;
    int i;
    if (!off) return 0;
    for (i = 0; i < MAX_DESCRIPTORS; ++i, off += 32) {
        uint32_t name;
        if (!read_at(pe, off, d, 32) || !u32(d + 4)) return 0;
        name = u32(d + 4);
        /* Old (version 1) descriptors hold addresses, not RVAs. */
        if (!(u32(d) & 1)) {
            if (name < pe->image_base || name - pe->image_base > 0xFFFFFFFFu) continue;
            name = (uint32_t)(name - pe->image_base);
        }
        if (is_steam_api(pe, name)) return 1;
    }
    return 0;
}

int pe_imports_steam_api(const char *path)
{
    struct pe pe;
    uint8_t h[64], coff[24], opt[240], s[40];
    uint32_t lfanew, dirs_at, ndirs, imp = 0, delay = 0;
    uint16_t nsec, optsize, magic;
    int i, r = -1;
    memset(&pe, 0, sizeof(pe));
    if (!(pe.f = fopen(path, "rb"))) return -1;
    if (fseek(pe.f, 0, SEEK_END) || (pe.size = ftell(pe.f)) < 64) goto out;
    if (!read_at(&pe, 0, h, 64) || h[0] != 'M' || h[1] != 'Z') goto out;
    lfanew = u32(h + 60);
    if ((uint64_t)lfanew + 24 > (uint64_t)pe.size) goto out;
    if (!read_at(&pe, lfanew, coff, 24) || memcmp(coff, "PE\0\0", 4)) goto out;
    nsec = u16(coff + 6);
    optsize = u16(coff + 20);
    if (!nsec || nsec > MAX_SECTIONS || optsize < 96 || optsize > sizeof(opt)) goto out;
    if (!read_at(&pe, lfanew + 24, opt, optsize)) goto out;
    magic = u16(opt);
    if (magic == 0x10B) { pe.image_base = u32(opt + 28); ndirs = u32(opt + 92); dirs_at = 96; }
    else if (magic == 0x20B && optsize >= 112) { pe.image_base = u32(opt + 24) | (uint64_t)u32(opt + 28) << 32; ndirs = u32(opt + 108); dirs_at = 112; }
    else goto out;
    if (ndirs > 1 && dirs_at + 16 <= optsize) imp = u32(opt + dirs_at + 8);
    if (ndirs > 13 && dirs_at + 112 <= optsize) delay = u32(opt + dirs_at + 104);
    for (i = 0; i < nsec; ++i) {
        if (!read_at(&pe, lfanew + 24 + optsize + (uint32_t)i * 40, s, 40)) goto out;
        pe.sec[i] = (struct section){u32(s + 12), u32(s + 8), u32(s + 20), u32(s + 16)};
    }
    pe.nsec = nsec;
    r = scan_imports(&pe, imp) || scan_delay(&pe, delay);
out:
    fclose(pe.f);
    return r;
}

int pe_machine(const char *path)
{
    uint8_t h[64], sig[6];
    struct pe pe = {0};
    uint32_t at;
    int r = -1;
    if (!(pe.f = fopen(path, "rb"))) return -1;
    if (fseek(pe.f, 0, SEEK_END) || (pe.size = ftell(pe.f)) < (long)sizeof(h)) goto out;
    if (!read_at(&pe, 0, h, sizeof(h)) || h[0] != 'M' || h[1] != 'Z') goto out;
    at = u32(h + 0x3c);
    if (!read_at(&pe, at, sig, sizeof(sig)) || memcmp(sig, "PE\0\0", 4)) goto out;
    switch (u16(sig + 4)) {
    case 0x14c: r = 32; break;
    case 0x8664: r = 64; break;
    default: r = 0; break;
    }
out:
    fclose(pe.f);
    return r;
}
