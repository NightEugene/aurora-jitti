#pragma once

class PersistentLog
{
public:
    static void install();
    static void flush();
    static bool verifyStorage();
};
