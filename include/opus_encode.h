#pragma once
#include <Arduino.h>

bool encodePcmToLengthPrefixedOpus(
    uint8_t* pcmData,
    size_t pcmLen,
    uint8_t* outData,
    size_t outMaxLen,
    size_t* outLen
);