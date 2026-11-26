#include "pch.h"
#include "switches.h"
#include "log.h"

#include <ctype.h>
#include <string.h>

static char g_disabled[512] = { 0 };

void SwitchesLoad(const char* folder)
{
    char path[MAX_PATH];
    sprintf_s(path, "%s\\disable.txt", folder);

    FILE* f = NULL;
    fopen_s(&f, path, "r");

    if (!f)
        return;

    size_t n = fread(g_disabled, 1, sizeof(g_disabled) - 1, f);
    g_disabled[n] = 0;
    fclose(f);
    _strlwr_s(g_disabled);
    Log("disable.txt: %s", g_disabled);
}

// Whole words only: "parttable" also turned off "table" (the gender table),
// "lipsynclog" lip sync.
bool PartDisabled(const char* part)
{
    size_t length = strlen(part);

    for (const char* at = strstr(g_disabled, part); at; at = strstr(at + 1, part))
    {
        bool start = at == g_disabled || !isalnum((unsigned char)at[-1]);
        bool end = !isalnum((unsigned char)at[length]);

        if (start && end)
            return true;
    }

    return false;
}
