/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOAXBV_RECOMP_SDL_APP_METADATA_H
#define DOAXBV_RECOMP_SDL_APP_METADATA_H

#include <SDL3/SDL.h>

/* PipeWire and PulseAudio save each stream's volume and mute by application
   name. Without metadata SDL names every program "SDL Application", so the
   game's audio would inherit a mute saved for any other SDL program, such as
   an editor. Call this before each SDL init: the first subsystem started
   differs between the runners and the tests. */
#define RECOMP_SDL_APP_NAME "DOAXBV"

static inline void recomp_sdl_set_app_metadata(void)
{
    SDL_SetAppMetadata(RECOMP_SDL_APP_NAME, NULL, NULL);
}

#endif
