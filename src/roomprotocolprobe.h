#pragma once

// Offline protocol regression checks; never connects or sends room messages.
class RoomProtocolProbe
{
public:
    static bool run();
};
