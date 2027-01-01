/* Taken from Autorun (https://github.com/autorunhq/autorun, commit
 * 19945cb65bf28a13173b7db3564eafbe00f47c9d, horizon-wine/source/autorun_update.c),
 * LGPL-2.1-or-later. Changes for SteamNX: the release is looked up at
 * the repository's current home (autorunhq/autorun) and only download links
 * there are accepted; curl_global_init is left to the app, which calls it once
 * at start (it isn't thread-safe and other threads use curl); own user agent;
 * the same code also looks up and downloads SteamNX's own releases (one
 * asset, SteamNX.nro, from modforgeyt/SteamNX) for the in-app updater. */
#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <curl/curl.h>
#include <switch.h>

#include "autorun_update.h"
#include "json_reader.h"

#define RELEASE_API "https://api.github.com/repos/autorunhq/autorun/releases/latest"
#define DOWNLOAD_PREFIX "https://github.com/autorunhq/autorun/releases/download/"
#define METADATA_MAX (1024u * 1024u)
#define ARCHIVE_MAX (1024u * 1024u * 1024u)

/* Where a release comes from. asset is the one file name wanted, or NULL for
 * Autorun's rule (its zip). */
struct release_source
{
    const char *api, *prefix, *agent, *asset;
    unsigned long long max;
};
static const struct release_source autorun_source =
    { RELEASE_API, DOWNLOAD_PREFIX, "SteamNX-AutorunSetup", NULL, ARCHIVE_MAX };
static const struct release_source steamnx_source =
    { "https://api.github.com/repos/modforgeyt/SteamNX/releases/latest",
      "https://github.com/modforgeyt/SteamNX/releases/download/", "SteamNX-Updater",
      "SteamNX.nro", 64u * 1024u * 1024u };

struct memory_buffer
{
    unsigned char *data;
    size_t size, capacity;
};

struct transfer_progress
{
    autorun_update_progress callback;
    void *opaque;
    int cancelled;
};


struct asset
{
    char name[256], url[768], digest[65];
    unsigned long long size;
    unsigned int fields;
};

struct download_stream
{
    FILE *file;
    Sha256Context hash;
    unsigned long long size, expected;
    int io_error, too_large;
};

static int add_size( size_t a, size_t b, size_t *result )
{
    if (b > SIZE_MAX - a) return 0;
    *result = a + b;
    return 1;
}

static size_t receive_memory( void *data, size_t size, size_t count, void *opaque )
{
    struct memory_buffer *buffer = opaque;
    unsigned char *grown;
    size_t bytes, needed, capacity;

    if (count && size > SIZE_MAX / count) return 0;
    bytes = size * count;
    if (!add_size( buffer->size, bytes, &needed ) || needed > METADATA_MAX) return 0;
    if (!add_size( needed, 1, &needed )) return 0;
    if (needed > buffer->capacity)
    {
        capacity = buffer->capacity ? buffer->capacity : 16384;
        while (capacity < needed)
        {
            if (capacity > (METADATA_MAX + 1) / 2) { capacity = METADATA_MAX + 1; break; }
            capacity *= 2;
        }
        if (!(grown = realloc( buffer->data, capacity ))) return 0;
        buffer->data = grown;
        buffer->capacity = capacity;
    }
    memcpy( buffer->data + buffer->size, data, bytes );
    buffer->size += bytes;
    buffer->data[buffer->size] = 0;
    return bytes;
}

static int transfer_callback( void *opaque, curl_off_t total, curl_off_t current,
                              curl_off_t upload_total, curl_off_t upload_current )
{
    struct transfer_progress *state = opaque;

    (void)upload_total;
    (void)upload_current;
    if (state->callback && state->callback( state->opaque,
            current > 0 ? (unsigned long long)current : 0,
            total > 0 ? (unsigned long long)total : 0 ))
        state->cancelled = 1;
    return state->cancelled;
}

static int set_https_options( CURL *curl, const char *agent )
{
    if (curl_easy_setopt( curl, CURLOPT_FOLLOWLOCATION, 1L ) ||
        curl_easy_setopt( curl, CURLOPT_MAXREDIRS, 5L ) ||
        curl_easy_setopt( curl, CURLOPT_CONNECTTIMEOUT, 12L ) ||
        curl_easy_setopt( curl, CURLOPT_TIMEOUT, 900L ) ||
        curl_easy_setopt( curl, CURLOPT_LOW_SPEED_LIMIT, 1024L ) ||
        curl_easy_setopt( curl, CURLOPT_LOW_SPEED_TIME, 30L ) ||
        curl_easy_setopt( curl, CURLOPT_NOSIGNAL, 1L ) ||
        curl_easy_setopt( curl, CURLOPT_SSL_VERIFYPEER, 1L ) ||
        curl_easy_setopt( curl, CURLOPT_SSL_VERIFYHOST, 2L ) ||
        curl_easy_setopt( curl, CURLOPT_USERAGENT, agent )) return 0;
#if LIBCURL_VERSION_NUM >= 0x075500
    if (curl_easy_setopt( curl, CURLOPT_PROTOCOLS_STR, "https" ) ||
        curl_easy_setopt( curl, CURLOPT_REDIR_PROTOCOLS_STR, "https" )) return 0;
#else
    if (curl_easy_setopt( curl, CURLOPT_PROTOCOLS, CURLPROTO_HTTPS ) ||
        curl_easy_setopt( curl, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTPS )) return 0;
#endif
    return 1;
}

static int digest( const char *text, char out[65] )
{
    size_t i;

    if (strncmp( text, "sha256:", 7 ) || strlen( text + 7 ) != 64) return 0;
    for (i = 0; i < 64; i++)
    {
        if (!isxdigit( (unsigned char)text[i + 7] )) return 0;
        out[i] = tolower( (unsigned char)text[i + 7] );
    }
    out[64] = 0;
    return 1;
}

static int parse_asset( struct parser *p, struct asset *asset )
{
    char key[64], hash[96];

    memset( asset, 0, sizeof(*asset) );
    if (!consume( p, '{' )) return 0;
    whitespace( p );
    if (p->p < p->end && *p->p == '}') { p->p++; return 1; }
    for (;;)
    {
        if (!json_string( p, key, sizeof(key) ) || !consume( p, ':' )) return 0;
        if (!strcmp( key, "name" )) { if ((asset->fields & 1) || !json_string( p, asset->name, sizeof(asset->name) )) return 0; asset->fields |= 1; }
        else if (!strcmp( key, "browser_download_url" )) { if ((asset->fields & 2) || !json_string( p, asset->url, sizeof(asset->url) )) return 0; asset->fields |= 2; }
        else if (!strcmp( key, "size" )) { if ((asset->fields & 4) || !json_uint( p, &asset->size )) return 0; asset->fields |= 4; }
        else if (!strcmp( key, "digest" ))
        {
            if (asset->fields & 8) return 0;
            whitespace( p );
            if (p->end - p->p >= 4 && !memcmp( p->p, "null", 4 )) p->p += 4;
            else if (!json_string( p, hash, sizeof(hash) ) || !digest( hash, asset->digest )) return 0;
            asset->fields |= 8;
        }
        else if (!skip_value( p )) return 0;
        whitespace( p );
        if (p->p < p->end && *p->p == '}') { p->p++; return 1; }
        if (p->p == p->end || *p->p++ != ',') return 0;
    }
}

static int zip_name( const char *name )
{
    size_t length = strlen( name );
    return length > 4 && !strcasecmp( name + length - 4, ".zip" );
}

static int canonical_asset( const struct asset *asset, const char *tag )
{
    char tagged[160];
    int length = snprintf( tagged, sizeof(tagged), "autorun-%s.zip", tag );
    return !strcasecmp( asset->name, "autorun.zip" ) ||
           (length > 0 && (size_t)length < sizeof(tagged) && !strcasecmp( asset->name, tagged ));
}

/* GitHub owner and repository names don't depend on letter case. */
static int official_url( const char *url, const struct release_source *src )
{
    /* No "..", escapes, queries or other tricks that could point the address
     * somewhere else once it is tidied up. */
    return !strncasecmp( url, src->prefix, strlen( src->prefix ) ) &&
           !strstr( url, ".." ) && !strpbrk( url, "%?#@\\ \t\r\n" );
}

static int parse_assets( struct parser *p, const char *tag, struct asset *chosen, const struct release_source *src )
{
    struct asset only = {0}, preferred = {0}, asset;
    unsigned int zip_count = 0, preferred_count = 0;

    if (!consume( p, '[' )) return 0;
    whitespace( p );
    if (p->p < p->end && *p->p == ']') { p->p++; return 0; }
    for (;;)
    {
        if (!parse_asset( p, &asset )) return 0;
        if (src->asset)
        {
            if (!strcmp( asset.name, src->asset ))
            {
                if (asset.fields != 15 || !asset.digest[0] || !asset.size || asset.size > src->max || !official_url( asset.url, src )) return 0;
                preferred_count++;
                preferred = asset;
            }
        }
        else if (asset.fields == 15 && asset.digest[0] && asset.size && asset.size <= ARCHIVE_MAX && zip_name( asset.name ) && official_url( asset.url, src ))
        {
            zip_count++;
            only = asset;
            if (canonical_asset( &asset, tag )) { preferred_count++; preferred = asset; }
        }
        whitespace( p );
        if (p->p < p->end && *p->p == ']') { p->p++; break; }
        if (p->p == p->end || *p->p++ != ',') return 0;
    }
    if (preferred_count == 1) *chosen = preferred;
    else if (!preferred_count && zip_count == 1) *chosen = only;
    else return 0;
    return 1;
}

static int release_tag( const unsigned char *data, size_t size, char *tag, size_t tag_size )
{
    struct parser p = {data, data + size, 0};
    char key[64];
    int found = 0;

    if (!consume( &p, '{' )) return 0;
    for (;;)
    {
        whitespace( &p );
        if (p.p < p.end && *p.p == '}') { p.p++; break; }
        if (!json_string( &p, key, sizeof(key) ) || !consume( &p, ':' )) return 0;
        if (!strcmp( key, "tag_name" ))
        {
            if (found || !json_string( &p, tag, tag_size ) || !tag[0]) return 0;
            found = 1;
        }
        else if (!skip_value( &p )) return 0;
        whitespace( &p );
        if (p.p < p.end && *p.p == '}') { p.p++; break; }
        if (p.p == p.end || *p.p++ != ',') return 0;
    }
    whitespace( &p );
    return found && p.p == p.end;
}

static int parse_release( const unsigned char *data, size_t size, struct autorun_release *release, const struct release_source *src )
{
    struct parser p;
    struct asset asset = {0};
    char key[64], tag[64];
    int draft = -1, prerelease = -1;
    unsigned int fields = 0;

    if (!data || !size || !release_tag( data, size, tag, sizeof(tag) )) return 0;
    p = (struct parser){data, data + size, 0};
    memset( release, 0, sizeof(*release) );
    if (!consume( &p, '{' )) return 0;
    for (;;)
    {
        whitespace( &p );
        if (p.p < p.end && *p.p == '}') { p.p++; break; }
        if (!json_string( &p, key, sizeof(key) ) || !consume( &p, ':' )) return 0;
        if (!strcmp( key, "tag_name" )) { if ((fields & 1) || !json_string( &p, release->tag, sizeof(release->tag) ) || strcmp( release->tag, tag )) return 0; fields |= 1; }
        else if (!strcmp( key, "name" )) { if (fields & 2) return 0; whitespace( &p ); if (!json_null( &p ) && !json_string( &p, release->name, sizeof(release->name) )) return 0; fields |= 2; }
        else if (!strcmp( key, "published_at" )) { if ((fields & 4) || !json_string( &p, release->published, sizeof(release->published) )) return 0; fields |= 4; }
        else if (!strcmp( key, "body" )) { if (fields & 8) return 0; whitespace( &p ); if (!json_null( &p ) && !json_string( &p, release->notes, sizeof(release->notes) )) return 0; fields |= 8; }
        else if (!strcmp( key, "draft" )) { if ((fields & 16) || !json_bool( &p, &draft )) return 0; fields |= 16; }
        else if (!strcmp( key, "prerelease" )) { if ((fields & 32) || !json_bool( &p, &prerelease )) return 0; fields |= 32; }
        else if (!strcmp( key, "assets" )) { if ((fields & 64) || !parse_assets( &p, tag, &asset, src )) return 0; fields |= 64; }
        else if (!skip_value( &p )) return 0;
        whitespace( &p );
        if (p.p < p.end && *p.p == '}') { p.p++; break; }
        if (p.p == p.end || *p.p++ != ',') return 0;
    }
    whitespace( &p );
    if (p.p != p.end || fields != 127 || draft || prerelease || !release->tag[0] || !asset.digest[0]) return 0;
    if (!release->name[0]) snprintf( release->name, sizeof(release->name), "%s", release->tag );
    memcpy( release->url, asset.url, sizeof(release->url) );
    memcpy( release->digest, asset.digest, sizeof(release->digest) );
    release->size = asset.size;
    return 1;
}

static enum autorun_update_result request_metadata( struct memory_buffer *body,
        const struct release_source *src, autorun_update_progress callback, void *opaque )
{
    CURL *curl;
    CURLcode code;
    struct curl_slist *headers = NULL;
    struct transfer_progress progress = {callback, opaque, 0};
    long status = 0;

    memset( body, 0, sizeof(*body) );
    if (!(curl = curl_easy_init())) return AUTORUN_UPDATE_NETWORK;
    headers = curl_slist_append( headers, "Accept: application/vnd.github+json" );
    headers = curl_slist_append( headers, "X-GitHub-Api-Version: 2022-11-28" );
    if (!headers || !set_https_options( curl, src->agent ) ||
        curl_easy_setopt( curl, CURLOPT_TIMEOUT, 45L ) ||
        curl_easy_setopt( curl, CURLOPT_URL, src->api ) ||
        curl_easy_setopt( curl, CURLOPT_HTTPHEADER, headers ) ||
        curl_easy_setopt( curl, CURLOPT_WRITEFUNCTION, receive_memory ) ||
        curl_easy_setopt( curl, CURLOPT_WRITEDATA, body ) ||
        curl_easy_setopt( curl, CURLOPT_NOPROGRESS, 0L ) ||
        curl_easy_setopt( curl, CURLOPT_XFERINFOFUNCTION, transfer_callback ) ||
        curl_easy_setopt( curl, CURLOPT_XFERINFODATA, &progress )) code = CURLE_FAILED_INIT;
    else code = curl_easy_perform( curl );
    curl_easy_getinfo( curl, CURLINFO_RESPONSE_CODE, &status );
    curl_slist_free_all( headers );
    curl_easy_cleanup( curl );
    if (progress.cancelled) return AUTORUN_UPDATE_CANCELLED;
    if (code != CURLE_OK) return AUTORUN_UPDATE_NETWORK;
    if (status == 404) return AUTORUN_UPDATE_NOT_FOUND;
    if (status < 200 || status >= 300) return AUTORUN_UPDATE_NETWORK;
    return AUTORUN_UPDATE_OK;
}

static enum autorun_update_result check_source( const struct release_source *src,
        struct autorun_release *release, autorun_update_progress callback, void *opaque )
{
    struct memory_buffer body;
    enum autorun_update_result result;

    if (!release) return AUTORUN_UPDATE_INVALID;
    result = request_metadata( &body, src, callback, opaque );
    if (result == AUTORUN_UPDATE_OK && !parse_release( body.data, body.size, release, src )) result = AUTORUN_UPDATE_INVALID;
    free( body.data );
    return result;
}

enum autorun_update_result autorun_update_check( struct autorun_release *release,
        autorun_update_progress callback, void *opaque )
{
    return check_source( &autorun_source, release, callback, opaque );
}

enum autorun_update_result steamnx_update_check( struct autorun_release *release,
        autorun_update_progress callback, void *opaque )
{
    return check_source( &steamnx_source, release, callback, opaque );
}

static size_t receive_file( void *data, size_t size, size_t count, void *opaque )
{
    struct download_stream *stream = opaque;
    size_t bytes;

    if (count && size > SIZE_MAX / count) { stream->too_large = 1; return 0; }
    bytes = size * count;
    if (bytes > ARCHIVE_MAX - stream->size || bytes > stream->expected - stream->size)
    { stream->too_large = 1; return 0; }
    if (fwrite( data, 1, bytes, stream->file ) != bytes) { stream->io_error = 1; return 0; }
    sha256ContextUpdate( &stream->hash, data, bytes );
    stream->size += bytes;
    return bytes;
}

static int make_updates( const char *runtime_dir, char *folder, size_t size )
{
    struct stat st;
    int length;

    if (!runtime_dir || !runtime_dir[0]) return 0;
    length = snprintf( folder, size, "%s%supdates", runtime_dir,
                       runtime_dir[strlen(runtime_dir) - 1] == '/' ? "" : "/" );
    if (length <= 0 || (size_t)length >= size) return 0;
    if (!mkdir( folder, 0777 )) return 1;
    return errno == EEXIST && !lstat( folder, &st ) && S_ISDIR( st.st_mode ) && !S_ISLNK( st.st_mode );
}

static int digest_matches( Sha256Context *context, const char *expected )
{
    static const char digits[] = "0123456789abcdef";
    unsigned char hash[SHA256_HASH_SIZE];
    char text[SHA256_HASH_SIZE * 2 + 1];
    size_t i;

    sha256ContextGetHash( context, hash );
    for (i = 0; i < sizeof(hash); i++)
    {
        text[i * 2] = digits[hash[i] >> 4];
        text[i * 2 + 1] = digits[hash[i] & 15];
    }
    text[64] = 0;
    return !strcasecmp( text, expected );
}

/* Downloads the release's asset to part, checking its size and SHA-256 as
 * it arrives. part is kept only when everything matched. */
static enum autorun_update_result download_verified( const struct release_source *src,
        const struct autorun_release *release, const char *part,
        autorun_update_progress callback, void *opaque )
{
    struct transfer_progress progress = {callback, opaque, 0};
    struct download_stream stream;
    CURL *curl = NULL;
    CURLcode code = CURLE_FAILED_INIT;
    long status = 0;
    enum autorun_update_result result;
    size_t i;

    if (!release || !part || !part[0] || !official_url( release->url, src ) ||
        !release->size || release->size > src->max || strlen( release->digest ) != 64)
        return AUTORUN_UPDATE_INVALID;
    for (i = 0; i < 64; i++) if (!isxdigit( (unsigned char)release->digest[i] )) return AUTORUN_UPDATE_INVALID;
    remove( part );
    memset( &stream, 0, sizeof(stream) );
    stream.expected = release->size;
    sha256ContextCreate( &stream.hash );
    if (!(stream.file = fopen( part, "wb" ))) return AUTORUN_UPDATE_IO;
    if ((curl = curl_easy_init()) &&
        set_https_options( curl, src->agent ) &&
        !curl_easy_setopt( curl, CURLOPT_URL, release->url ) &&
        !curl_easy_setopt( curl, CURLOPT_WRITEFUNCTION, receive_file ) &&
        !curl_easy_setopt( curl, CURLOPT_WRITEDATA, &stream ) &&
        !curl_easy_setopt( curl, CURLOPT_NOPROGRESS, 0L ) &&
        !curl_easy_setopt( curl, CURLOPT_XFERINFOFUNCTION, transfer_callback ) &&
        !curl_easy_setopt( curl, CURLOPT_XFERINFODATA, &progress ))
        code = curl_easy_perform( curl );
    if (curl) { curl_easy_getinfo( curl, CURLINFO_RESPONSE_CODE, &status ); curl_easy_cleanup( curl ); }
    if (fflush( stream.file )) stream.io_error = 1;
    if (fsync( fileno( stream.file ) )) stream.io_error = 1;
    if (fclose( stream.file )) stream.io_error = 1;
    stream.file = NULL;
    if (progress.cancelled) result = AUTORUN_UPDATE_CANCELLED;
    else if (stream.io_error) result = AUTORUN_UPDATE_IO;
    else if (stream.too_large) result = AUTORUN_UPDATE_INVALID;
    else if (code != CURLE_OK || status < 200 || status >= 300) result = status == 404 ? AUTORUN_UPDATE_NOT_FOUND : AUTORUN_UPDATE_NETWORK;
    else if (stream.size != release->size) result = AUTORUN_UPDATE_INVALID;
    else if (!digest_matches( &stream.hash, release->digest )) result = AUTORUN_UPDATE_HASH;
    else result = AUTORUN_UPDATE_OK;
    if (result != AUTORUN_UPDATE_OK) remove( part );
    return result;
}

/* A fan-made port's file from its author's GitHub release (ports.c): the
 * address made from the repository, tag and file name in SteamNX's list, and
 * the file checked against the size and SHA-256 pinned there. part is kept
 * only when everything matched. */
enum autorun_update_result port_file_download( const char *repo, const char *tag, const char *asset,
        unsigned long long size, const char *sha256, const char *part,
        autorun_update_progress callback, void *opaque )
{
    char prefix[320];
    struct autorun_release release;
    struct release_source src = { NULL, prefix, "SteamNX-Ports", NULL, 256u * 1024u * 1024u };
    const char *s;

    if (!repo || !tag || !asset || !sha256 || !part) return AUTORUN_UPDATE_INVALID;
    /* owner/name, a tag and a file name of plain characters only */
    for (s = repo; *s; s++) if (!isalnum( (unsigned char)*s ) && !strchr( "-_./", *s )) return AUTORUN_UPDATE_INVALID;
    for (s = tag; *s; s++) if (!isalnum( (unsigned char)*s ) && !strchr( "-_.", *s )) return AUTORUN_UPDATE_INVALID;
    for (s = asset; *s; s++) if (!isalnum( (unsigned char)*s ) && !strchr( "-_.", *s )) return AUTORUN_UPDATE_INVALID;
    if (!strchr( repo, '/' ) || strchr( strchr( repo, '/' ) + 1, '/' ) || strstr( repo, ".." ) || strstr( tag, ".." ) || strstr( asset, ".." ))
        return AUTORUN_UPDATE_INVALID;
    memset( &release, 0, sizeof(release) );
    if ((size_t)snprintf( prefix, sizeof(prefix), "https://github.com/%s/releases/download/", repo ) >= sizeof(prefix) ||
        (size_t)snprintf( release.url, sizeof(release.url), "%s%s/%s", prefix, tag, asset ) >= sizeof(release.url) ||
        strlen( sha256 ) != 64)
        return AUTORUN_UPDATE_INVALID;
    snprintf( release.digest, sizeof(release.digest), "%s", sha256 );
    release.size = size;
    return download_verified( &src, &release, part, callback, opaque );
}

enum autorun_update_result autorun_update_download( const char *runtime_dir,
        const struct autorun_release *release, char *path, size_t path_size,
        autorun_update_progress callback, void *opaque )
{
    char folder[768], part[800], final[800];
    enum autorun_update_result result;

    if (!release || !path || !path_size) return AUTORUN_UPDATE_INVALID;
    path[0] = 0;
    if (!make_updates( runtime_dir, folder, sizeof(folder) )) return AUTORUN_UPDATE_IO;
    if ((size_t)snprintf( part, sizeof(part), "%s/release.zip.part", folder ) >= sizeof(part) ||
        (size_t)snprintf( final, sizeof(final), "%s/release.zip", folder ) >= sizeof(final) ||
        strlen( final ) >= path_size)
        return AUTORUN_UPDATE_INVALID;
    result = download_verified( &autorun_source, release, part, callback, opaque );
    if (result != AUTORUN_UPDATE_OK) return result;
    remove( final );
    if (rename( part, final )) { remove( part ); return AUTORUN_UPDATE_IO; }
    snprintf( path, path_size, "%s", final );
    return AUTORUN_UPDATE_OK;
}

enum autorun_update_result steamnx_update_download( const struct autorun_release *release,
        const char *part, autorun_update_progress callback, void *opaque )
{
    return download_verified( &steamnx_source, release, part, callback, opaque );
}

const char *autorun_update_error( enum autorun_update_result result )
{
    switch (result)
    {
    case AUTORUN_UPDATE_OK: return "The update is ready.";
    case AUTORUN_UPDATE_CANCELLED: return "The update was cancelled.";
    case AUTORUN_UPDATE_NETWORK: return "Could not download the update from GitHub.";
    case AUTORUN_UPDATE_NOT_FOUND: return "No official Autorun update was found.";
    case AUTORUN_UPDATE_INVALID: return "GitHub returned an invalid Autorun release.";
    case AUTORUN_UPDATE_IO: return "The update could not be written to the SD card.";
    case AUTORUN_UPDATE_HASH: return "The update failed SHA-256 verification.";
    }
    return "The update failed.";
}
