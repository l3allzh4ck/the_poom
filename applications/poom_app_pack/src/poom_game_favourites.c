// SPDX-License-Identifier: MIT
// Copyright (c) 2026 THE POOM

/**
 * @file poom_game_favourites.c
 * @brief Ordered favourite game list stored as a text file on the SD card.
 */

#include "poom_game_favourites.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

/** @brief Temporary file written first so a failed save never truncates the list. */
#define POOM_GAME_FAVOURITES_TMP_FILE POOM_GAME_FAVOURITES_DIR "/favourites.tmp"
/** @brief Only paths on the SD card are accepted. */
#define POOM_GAME_FAVOURITES_SD_PREFIX "/sdcard/"

/**
 * @brief Removes trailing line-break and space characters in place.
 *
 * @param[in,out] line Line to trim.
 */
static void poom_game_favourites_trim_(char* line)
{
    size_t len = strlen(line);

    while((len > 0U) &&
          ((line[len - 1U] == '\n') || (line[len - 1U] == '\r') || (line[len - 1U] == ' ') ||
           (line[len - 1U] == '\t')))
    {
        line[--len] = '\0';
    }
}

/**
 * @brief Reads favourites from one file and appends valid, unique entries.
 *
 * @param[in,out] favs List to append to.
 * @param[in] file_path File to read.
 *
 * @return `true` if the file could be opened.
 */
static bool poom_game_favourites_read_file_(poom_game_favourites_t* favs, const char* file_path)
{
    char line[POOM_GAME_FAVOURITES_PATH_LEN + 2U];
    FILE* file = fopen(file_path, "r");

    if(file == NULL)
    {
        return false;
    }

    while(fgets(line, sizeof(line), file) != NULL)
    {
        const bool complete = (strchr(line, '\n') != NULL) || feof(file);

        if(!complete)
        {
            /* Skip the rest of an over-long line instead of storing a cut path. */
            int c;
            do
            {
                c = fgetc(file);
            } while((c != '\n') && (c != EOF));
            continue;
        }

        poom_game_favourites_trim_(line);
        if((line[0] == '\0') || (line[0] == '#'))
        {
            continue;
        }

        if((strncmp(line, POOM_GAME_FAVOURITES_SD_PREFIX, strlen(POOM_GAME_FAVOURITES_SD_PREFIX)) != 0) ||
           (strlen(line) >= POOM_GAME_FAVOURITES_PATH_LEN) || (poom_game_favourites_find(favs, line) >= 0))
        {
            continue;
        }

        if(favs->count >= POOM_GAME_FAVOURITES_MAX)
        {
            break;
        }

        (void)memcpy(favs->paths[favs->count], line, strlen(line) + 1U);
        favs->count++;
    }

    (void)fclose(file);
    return true;
}

esp_err_t poom_game_favourites_load(poom_game_favourites_t* favs)
{
    if(favs == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    favs->count = 0U;

    if(!poom_game_favourites_read_file_(favs, POOM_GAME_FAVOURITES_FILE))
    {
        /* A save interrupted between remove and rename leaves only the temporary file. */
        (void)poom_game_favourites_read_file_(favs, POOM_GAME_FAVOURITES_TMP_FILE);
    }

    return ESP_OK;
}

esp_err_t poom_game_favourites_save(const poom_game_favourites_t* favs)
{
    struct stat st;
    FILE* file;
    bool write_ok = true;

    if(favs == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if(stat(POOM_GAME_FAVOURITES_DIR, &st) != 0)
    {
        if(mkdir(POOM_GAME_FAVOURITES_DIR, 0775) != 0)
        {
            return ESP_FAIL;
        }
    }

    file = fopen(POOM_GAME_FAVOURITES_TMP_FILE, "w");
    if(file == NULL)
    {
        return ESP_FAIL;
    }

    if(fputs("# THE GAMER favourites, one game path per line, in menu order.\n", file) < 0)
    {
        write_ok = false;
    }

    for(uint8_t i = 0U; write_ok && (i < favs->count); i++)
    {
        if(fprintf(file, "%s\n", favs->paths[i]) < 0)
        {
            write_ok = false;
        }
    }

    if(fclose(file) != 0)
    {
        write_ok = false;
    }

    if(!write_ok)
    {
        (void)remove(POOM_GAME_FAVOURITES_TMP_FILE);
        return ESP_FAIL;
    }

    /* FAT cannot rename over an existing file, so the old list is removed first. */
    (void)remove(POOM_GAME_FAVOURITES_FILE);
    if(rename(POOM_GAME_FAVOURITES_TMP_FILE, POOM_GAME_FAVOURITES_FILE) != 0)
    {
        return ESP_FAIL;
    }

    return ESP_OK;
}

int poom_game_favourites_find(const poom_game_favourites_t* favs, const char* path)
{
    if((favs == NULL) || (path == NULL))
    {
        return -1;
    }

    for(uint8_t i = 0U; i < favs->count; i++)
    {
        if(strcmp(favs->paths[i], path) == 0)
        {
            return (int)i;
        }
    }

    return -1;
}

esp_err_t poom_game_favourites_toggle(poom_game_favourites_t* favs, const char* path, bool* out_is_favourite)
{
    const int index = poom_game_favourites_find(favs, path);
    char removed[POOM_GAME_FAVOURITES_PATH_LEN];
    esp_err_t err;

    if((favs == NULL) || (path == NULL))
    {
        return ESP_ERR_INVALID_ARG;
    }

    if(index >= 0)
    {
        (void)snprintf(removed, sizeof(removed), "%s", favs->paths[index]);
        poom_game_favourites_remove_at(favs, (uint8_t)index);
        err = poom_game_favourites_save(favs);
        if(err != ESP_OK)
        {
            /* Put the entry back where it was so memory matches the file. */
            for(uint8_t i = favs->count; i > (uint8_t)index; i--)
            {
                (void)memcpy(favs->paths[i], favs->paths[i - 1U], POOM_GAME_FAVOURITES_PATH_LEN);
            }
            (void)snprintf(favs->paths[index], POOM_GAME_FAVOURITES_PATH_LEN, "%s", removed);
            favs->count++;
            return err;
        }

        if(out_is_favourite != NULL)
        {
            *out_is_favourite = false;
        }
        return ESP_OK;
    }

    if(strlen(path) >= POOM_GAME_FAVOURITES_PATH_LEN)
    {
        return ESP_ERR_INVALID_SIZE;
    }

    if(favs->count >= POOM_GAME_FAVOURITES_MAX)
    {
        return ESP_ERR_NO_MEM;
    }

    (void)snprintf(favs->paths[favs->count], POOM_GAME_FAVOURITES_PATH_LEN, "%s", path);
    favs->count++;

    err = poom_game_favourites_save(favs);
    if(err != ESP_OK)
    {
        favs->count--;
        return err;
    }

    if(out_is_favourite != NULL)
    {
        *out_is_favourite = true;
    }
    return ESP_OK;
}

void poom_game_favourites_remove_at(poom_game_favourites_t* favs, uint8_t index)
{
    if((favs == NULL) || (index >= favs->count))
    {
        return;
    }

    for(uint8_t i = index; (uint8_t)(i + 1U) < favs->count; i++)
    {
        (void)memcpy(favs->paths[i], favs->paths[i + 1U], POOM_GAME_FAVOURITES_PATH_LEN);
    }

    favs->count--;
}

void poom_game_favourites_swap(poom_game_favourites_t* favs, uint8_t a, uint8_t b)
{
    char tmp[POOM_GAME_FAVOURITES_PATH_LEN];

    if((favs == NULL) || (a >= favs->count) || (b >= favs->count) || (a == b))
    {
        return;
    }

    (void)memcpy(tmp, favs->paths[a], sizeof(tmp));
    (void)memcpy(favs->paths[a], favs->paths[b], sizeof(tmp));
    (void)memcpy(favs->paths[b], tmp, sizeof(tmp));
}

void poom_game_favourites_display_name(const char* path, char* out, size_t out_len)
{
    const char* base;
    size_t len;

    if((out == NULL) || (out_len == 0U))
    {
        return;
    }

    out[0] = '\0';
    if(path == NULL)
    {
        return;
    }

    base = strrchr(path, '/');
    base = (base != NULL) ? (base + 1) : path;
    len = strlen(base);

    if((len > 4U) && (strcasecmp(&base[len - 4U], ".bin") == 0))
    {
        len -= 4U;
    }

    if(len >= out_len)
    {
        len = out_len - 1U;
    }

    (void)memcpy(out, base, len);
    out[len] = '\0';
}
