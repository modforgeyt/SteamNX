/* Installs and updates Autorun from inside SteamNX, so this app is
 * the only thing to put on the SD card. The work is Autorun's own updater and
 * installer (source/autorun): the newest official release is looked up on
 * GitHub, its zip is downloaded over HTTPS and checked against the SHA-256
 * GitHub publishes for it, then installed into switch/wine with a journal, so
 * a failed or interrupted install is rolled back. */
#ifndef AUTORUN_SETUP_H
#define AUTORUN_SETUP_H

enum autorun_job { AUTORUN_IDLE, AUTORUN_CHECKING, AUTORUN_DOWNLOADING, AUTORUN_INSTALLING };

struct autorun_view
{
    enum autorun_job job;
    int present;        /* the runtime NRO is on the card */
    int checked;        /* GitHub answered with a usable release */
    int update;         /* that release differs from the installed one */
    int installed_now;  /* an install from this app finished this session */
    int committing;     /* files are being put in place: can't cancel or quit */
    int recovery;       /* a failed install couldn't be undone */
    char installed[64]; /* tag of the installed release, "" when unknown */
    char latest[64], published[32], digest[65];
    unsigned long long size, current, total;
    char phase[64];
    char error[256];
};

void autorun_setup_start(const char *runtime_dir); /* recovers, then checks GitHub */
void autorun_setup_status(struct autorun_view *out);
int autorun_setup_check(void);   /* look on GitHub again; 0 when busy */
int autorun_setup_install(void); /* download and install the latest; 0 when busy */
void autorun_setup_cancel(void); /* ignored while files are being put in place */
void autorun_setup_stop(void);   /* at exit: cancels and waits */

#endif
