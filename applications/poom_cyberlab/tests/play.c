// SPDX-License-Identifier: MIT
// Host-only preview. Uses the same eight text rows and keys as the handheld.
#include "../notebook.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

int main(int argc, char** argv)
{
    Notebook ui = {.seed = argc > 1 ? (uint32_t)strtoul(argv[1], NULL, 0) : 1};
    if(argc > 1 && !replay_case(&ui, argv[1]))
    {
        char level, tail;
        unsigned mask, seed;
        if(sscanf(argv[1], "%c-%2x-%8x%c", &level, &mask, &seed, &tail) == 3)
        {
            if(!mask || mask > ALL_SKILLS ||
               (level != 'N' && level != 'B' && level != 'I'))
                return 2;
            ui.now      = (uint32_t)time(NULL);
            ui.seed     = seed;
            ui.practice = mask;
            press(&ui, ACCEPT);
            ui.categories       = 1;
            ui.enabled[GENERAL] = mask;
            press(&ui, ACCEPT);
            if(level != 'N')
                press(&ui, DOWN);
            if(level == 'I')
                press(&ui, DOWN);
            press(&ui, ACCEPT);
        }
    }
    for(;;)
    {
        render(&ui);
        puts("+---------------------+");
        for(unsigned i = 0; i < 8; ++i)
            printf("|%-21s|\n", ui.lines[i]);
        puts("+---------------------+");
        printf("w/s move, a select, b back, h help, j/l pages, q quit > ");
        fflush(stdout);
        char line[32];
        if(!fgets(line, sizeof line, stdin))
            break;
        Key key;
        switch(line[0])
        {
            case 'w':
                key = UP;
                break;
            case 's':
                key = DOWN;
                break;
            case 'a':
                key = ACCEPT;
                break;
            case 'b':
                key = BACK;
                break;
            case 'h':
                key = HOLD_A;
                break;
            case 'j':
                key = PREV;
                break;
            case 'l':
                key = NEXT;
                break;
            case 'q':
                return 0;
            default:
                continue;
        }
        ui.now = (uint32_t)time(NULL);
        if(!press(&ui, key))
            break;
    }
    return 0;
}
