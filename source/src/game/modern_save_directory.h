#ifndef ARCANUM_MODERN_SAVE_DIRECTORY_H_
#define ARCANUM_MODERN_SAVE_DIRECTORY_H_
#include <stdbool.h>
#include <stddef.h>

typedef enum ModernSaveDirectoryResult {
    SAVE_DIRECTORY_OK,
    SAVE_DIRECTORY_UNCHANGED,
    SAVE_DIRECTORY_INVALID,
    SAVE_DIRECTORY_CONFLICT,
    SAVE_DIRECTORY_IO_ERROR,
    SAVE_DIRECTORY_CONFIG_ERROR,
    SAVE_DIRECTORY_ORIGINALS_RETAINED,
} ModernSaveDirectoryResult;

/* Load/activate preferences on the game thread. Changing a directory only
 * commits the preference; reload it after joining the filesystem worker. */
void modern_save_directory_init(void);
bool modern_save_directory_prepare(const char* module);
const char* modern_save_directory_get(void);
const char* modern_save_directory_default(void);
ModernSaveDirectoryResult modern_save_directory_change(const char* directory, bool move);
bool modern_save_directory_resolve(const char* path, char* out, size_t capacity);
#endif
