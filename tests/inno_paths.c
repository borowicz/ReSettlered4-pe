/* Deterministic path validation tests for untrusted Inno file entries. */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#include "../runtime/inno.h"

static void expect(bool actual, const char *message)
{
    if (!actual) {
        fprintf(stderr, "FAIL: %s\n", message);
        exit(1);
    }
}

static void accept(const char *path)
{
    expect(inno_test_safe_path(path), path);
}

static void reject(const char *path)
{
    expect(!inno_test_safe_path(path), path);
}

int main(void)
{
    accept("Config/settings.ini");
    accept("Gfx/menu background.gfx");
    accept("folder\\nested\\file.bin");
    accept("folder/caf\xC3\xA9.gfx");

    reject("");
    reject("/");
    reject("/outside/file");
    reject("\\\\server\\share\\file");
    reject("C:\\outside\\file");
    reject("../outside");
    reject("folder/../outside");
    reject("./file");
    reject("folder//file");
    reject("folder/");
#ifdef _WIN32
    reject("CON");
    reject("con.txt");
    reject("nested/NUL");
    reject("PRN.log");
    reject("AUX.txt");
    reject("COM1.bin");
    reject("LPT9.txt");
    reject("COM\xC2\xB9.txt");
    reject("COM\xC2\xB2.txt");
    reject("COM\xC2\xB3.txt");
    reject("LPT\xC2\xB9.log");
    reject("CONIN$");
    reject("CONOUT$");
    reject("CLOCK$");
    reject("trailing.");
    reject("trailing ");
    reject("nested/bad<name");
    reject("nested/bad>name");
    reject("nested/bad:name");
    reject("nested/bad\"name");
    reject("nested/bad|name");
    reject("nested/bad?name");
    reject("nested/bad*name");
    const char control[] = {'n','e','s','t','e','d','/','b','a','d',1,'x',0};
    reject(control);
#endif
    puts("PASS: Inno archive path validation tests");
    return 0;
}
