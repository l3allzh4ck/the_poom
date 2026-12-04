// SPDX-License-Identifier: MIT
// Copyright (c) 2026 THE POOM

/**
 * @file poom_game_favourites.h
 * @brief Ordered list of favourite game binaries, persisted as a text file on the SD card.
 *
 * @details The list is stored as one absolute path per line, in display order, so it
 *          survives firmware flashes and NVS erases and can be edited on a PC. Lines
 *          that are empty or start with `#` are ignored. The caller is responsible for
 *          mounting the SD card before calling the load and save functions.
 */

#ifndef POOM_GAME_FAVOURITES_H
#define POOM_GAME_FAVOURITES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Directory that holds the POOM settings files on the SD card. */
#ifndef POOM_GAME_FAVOURITES_DIR
#define POOM_GAME_FAVOURITES_DIR "/sdcard/poom"
#endif

/** @brief Favourites file, one absolute game path per line. */
#ifndef POOM_GAME_FAVOURITES_FILE
#define POOM_GAME_FAVOURITES_FILE POOM_GAME_FAVOURITES_DIR "/favourites.txt"
#endif

/** @brief Maximum number of favourites kept in the list. */
#define POOM_GAME_FAVOURITES_MAX      (32U)
/** @brief Maximum stored path length, including the terminating null character. */
#define POOM_GAME_FAVOURITES_PATH_LEN (128U)

/**
 * @brief In-memory favourites list.
 */
typedef struct
{
    /**< Number of valid entries in `paths`. */
    uint8_t count;
    /**< Absolute game paths in display order. */
    char paths[POOM_GAME_FAVOURITES_MAX][POOM_GAME_FAVOURITES_PATH_LEN];
} poom_game_favourites_t;

/**
 * @brief Loads the favourites list from the SD card.
 *
 * @param[out] favs List to fill. It is emptied first.
 *
 * @return `ESP_OK` on success, including when no favourites file exists yet.
 * @return `ESP_ERR_INVALID_ARG` if `favs` is null.
 */
esp_err_t poom_game_favourites_load(poom_game_favourites_t* favs);

/**
 * @brief Writes the favourites list to the SD card, replacing the previous file.
 *
 * @param[in] favs List to store.
 *
 * @return `ESP_OK` on success, or an error if the file could not be written.
 */
esp_err_t poom_game_favourites_save(const poom_game_favourites_t* favs);

/**
 * @brief Finds a path in the list.
 *
 * @param[in] favs List to search.
 * @param[in] path Absolute path to look for.
 *
 * @return Index of the entry, or `-1` if the path is not a favourite.
 */
int poom_game_favourites_find(const poom_game_favourites_t* favs, const char* path);

/**
 * @brief Adds a path to the end of the list, or removes it if it is already there, then saves.
 *
 * @param[in,out] favs List to update.
 * @param[in] path Absolute path of the game binary.
 * @param[out] out_is_favourite Optional. Set to the new favourite state of `path`.
 *
 * @return `ESP_OK` on success.
 * @return `ESP_ERR_INVALID_SIZE` if the path is too long to store.
 * @return `ESP_ERR_NO_MEM` if the list is full.
 * @return Another error if the file could not be written; the list is left unchanged.
 */
esp_err_t poom_game_favourites_toggle(poom_game_favourites_t* favs, const char* path, bool* out_is_favourite);

/**
 * @brief Removes the entry at an index without saving.
 *
 * @param[in,out] favs List to update.
 * @param[in] index Entry to remove.
 */
void poom_game_favourites_remove_at(poom_game_favourites_t* favs, uint8_t index);

/**
 * @brief Swaps two entries without saving.
 *
 * @param[in,out] favs List to update.
 * @param[in] a First index.
 * @param[in] b Second index.
 */
void poom_game_favourites_swap(poom_game_favourites_t* favs, uint8_t a, uint8_t b);

/**
 * @brief Formats a short display name for a game path.
 *
 * @details Uses the file name without directories and without a `.bin` extension.
 *
 * @param[in] path Absolute game path.
 * @param[out] out Output buffer.
 * @param[in] out_len Output buffer size; the name is cut to fit.
 */
void poom_game_favourites_display_name(const char* path, char* out, size_t out_len);

#ifdef __cplusplus
}
#endif

#endif /* POOM_GAME_FAVOURITES_H */
