#pragma once
// Online probe: the in-app stand-in for Konami's game servers (gate_server.cpp).
#include <cstdint>

namespace gate
{
    void SetKey(const uint8_t* key, uint32_t length);   // the title's Blowfish key (sub_839DB290)
    void Connected(uint32_t socket);
    void Closed(uint32_t socket);
    void Sent(uint32_t socket, const uint8_t* data, uint32_t length);
    bool Readable(uint32_t socket);
    int Receive(uint32_t socket, uint8_t* out, uint32_t max);   // -1: nothing yet
}
