#ifndef HOLO_PROJECT_IO_H
#define HOLO_PROJECT_IO_H

#include "model.h"

/* Save/load raw logo project (.holologo.json) including layers & holocall settings.
   Returns 1 on success, 0 on error (writing reason to errbuf if non-NULL). */
int project_save_json(const LogoProject *proj, const char *path, char *errbuf, size_t errsz);
int project_load_json(LogoProject *proj, const char *path, char *errbuf, size_t errsz);

/* Save/load 18-key Holocall preset JSON compatible with holocall.py & studio.html */
int holo_preset_save_json(const HoloConfig *cfg, const char *path, char *errbuf, size_t errsz);
int holo_preset_load_json(HoloConfig *cfg, const char *path, char *errbuf, size_t errsz);

#endif /* HOLO_PROJECT_IO_H */
