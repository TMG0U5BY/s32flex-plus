/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* What this firmware calls itself, in one place: label, maker, model, version, and the sources it was built from. Whatever shows one
 * of them takes it from here: the records and answers for a controller (info.c, arc.c), discovery (mdns.c), the web page and its
 * JSON (web_state.c). tests/test_version.py reads this file and compares every one of these places with it.
 *
 * The versions of the network part in the same records (arcp_vers, router_vers, the board record) say which protocol we speak. They
 * stay as real units send them and are not ours to count. */
#ifndef VERSION_H
#define VERSION_H

#define FW_LABEL  "AoIP mode"           /* on the owner's web page only, where the SoundGrid firmware of the same box says "Normal
                                            mode"; never in a name that goes on the network */
#define FW_MAKER  "OpenStbx"             /* 8 characters at most: the fields for it are that long */
#define FW_MODEL  "S32"                  /* 8 at most. Also the name of the product */
#define FW_MAJOR  0
#define FW_MINOR  2
#define FW_PATCH  0

#define FW_TEXT_(x) #x
#define FW_TEXT(x)  FW_TEXT_(x)
#define FW_VERSION  FW_TEXT(FW_MAJOR) "." FW_TEXT(FW_MINOR) "." FW_TEXT(FW_PATCH)
/* As the four bytes of a record: major, minor, patch in 16 bits. */
#define FW_VERSION_BYTES FW_MAJOR, FW_MINOR, FW_PATCH >> 8, FW_PATCH & 255

/* FW_DATE and FW_COMMIT: the git commit that the sources are, its date and its short name, with a + behind it if a file differed
 * from that commit. stamp.sh writes them to build.h in the build folder; the date is the one of the commit, not of the build, so
 * that the same sources give the same program. Tests that show no build are compiled without them. */
#ifdef FW_STAMPED
#include "build.h"
#else
#define FW_DATE   "0000-00-00"
#define FW_COMMIT "unknown"
#endif
#define FW_BUILD  FW_VERSION " " FW_DATE " " FW_COMMIT   /* 31 characters at most: the text of the product version in info.c */

_Static_assert(sizeof FW_MAKER <= 9 && sizeof FW_MODEL <= 9 && FW_MAJOR < 256 && FW_MINOR < 256 && FW_PATCH < 65536 && sizeof FW_BUILD <= 32,
               "a field of the records is shorter than that");

#endif
