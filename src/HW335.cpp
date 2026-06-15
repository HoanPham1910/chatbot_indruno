#include "HW335.h"
#include <Arduino.h>
#include <Adafruit_NeoPixel.h>

#define HW335_PIN         1
#define HW335_NUMPIXELS   3

static Adafruit_NeoPixel pixels(
    HW335_NUMPIXELS,
    HW335_PIN,
    NEO_GRB + NEO_KHZ800
);

void HW335_Init()
{
    pixels.begin();
    pixels.clear();
    pixels.show();
}

void HW335_SetColor(uint8_t r, uint8_t g, uint8_t b)
{
    for(int i = 0; i < HW335_NUMPIXELS; i++)
    {
        pixels.setPixelColor(i, pixels.Color(r, g, b));
    }

    pixels.show();
}

void HW335_WifiConnecting()
{
    HW335_SetColor(255, 0, 0);
}

void HW335_WifiConnected()
{
    HW335_SetColor(0, 0, 255);
}

void HW335_Playing()
{
    HW335_SetColor(0, 255, 0); 
}

void HW335_OTA()
{
    HW335_SetColor(255, 128, 0);
}
bool HW335_RedLed()
{
    static unsigned long lastTime = 0;
    static bool started = false;

    if (!started)
    {
        HW335_Red();
        lastTime = millis();
        started = true;
    }

    if (millis() - lastTime >= 3000)
    {
        started = false;
        return true;
    }

    return false;
}

bool HW335_GreenLed()
{
    static unsigned long lastTime = 0;
    static bool started = false;

    if (!started)
    {
        HW335_Green();
        lastTime = millis();
        started = true;
    }

    if (millis() - lastTime >= 3000)
    {
        started = false;
        return true;
    }

    return false;
}

bool HW335_LedSequence()
{
    static unsigned long lastTime = 0;
    static int seqStep = 0;
    static int count = 0;

    if (millis() - lastTime >= 100)
    {
        lastTime = millis();

        pixels.clear();

        if(seqStep == 0)
            pixels.setPixelColor(0, pixels.Color(255,0,0));
        else if(seqStep == 1)
            pixels.setPixelColor(1, pixels.Color(0,255,0));
        else if(seqStep == 2)
            pixels.setPixelColor(2, pixels.Color(0,0,255));

        pixels.show();

        seqStep++;

        if(seqStep > 2)
        {
            seqStep = 0;
            count++;
        }

        if(count >= 10)
        {
            count = 0;
            seqStep = 0;
            return true;
        }
    }

    return false;
}
