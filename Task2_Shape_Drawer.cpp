#include "mbed.h"
#include "C12832.h"
#include <cmath>

// LED class from the supplied example. The LEDs are active low.
class LED
{
protected:
    DigitalOut outputSignal;
    bool status;

public:
    LED(PinName pin) : outputSignal(pin)
    {
        off();
    }

    void on(void)
    {
        outputSignal = 0;
        status = true;
    }

    void off(void)
    {
        outputSignal = 1;
        status = false;
    }

    void toggle(void)
    {
        if (status)
            off();
        else
            on();
    }

    bool getStatus(void)
    {
        return status;
    }
};

// Potentiometer class from the supplied coursework example. Do not modify.
class Potentiometer
{
private:
    AnalogIn inputSignal;
    float VDD, currentSampleNorm, currentSampleVolts;

public:
    Potentiometer(PinName pin, float v) : inputSignal(pin), VDD(v) {}

    float amplitudeVolts(void)
    {
        return (inputSignal.read() * VDD);
    }

    float amplitudeNorm(void)
    {
        return inputSignal.read();
    }

    void sample(void)
    {
        currentSampleNorm = inputSignal.read();
        currentSampleVolts = currentSampleNorm * VDD;
    }

    const float getCurrentSampleNorm(void)
    {
        return currentSampleNorm;
    }

    const float getCurrentSampleVolts(void)
    {
        return currentSampleVolts;
    }
};

class SamplingPotentiometer : public Potentiometer
{
private:
    float samplingFrequency, samplingPeriod;
    Ticker sampler;

public:
    SamplingPotentiometer(PinName p, float v, float fs) : Potentiometer(p, v)
    {
        samplingFrequency = fs;
        samplingPeriod = 1.0f / samplingFrequency;
        sampler.attach(callback(this, &SamplingPotentiometer::sample), samplingPeriod);
    }
};

// The interrupt handlers only record button events. The main loop does the work.
volatile uint8_t buttonEvents = 0;
const uint8_t UP_EVENT = 1;
const uint8_t DOWN_EVENT = 2;
const uint8_t FIRE_EVENT = 4;

void upISR()
{
    buttonEvents |= UP_EVENT;
}

void downISR()
{
    buttonEvents |= DOWN_EVENT;
}

void fireISR()
{
    buttonEvents |= FIRE_EVENT;
}

enum ProgramState
{
    selectPoint,
    shapeMenu,
    setSize,
    shapeOptions,
    showMeasurements
};

enum ShapeType
{
    circleShape,
    squareShape,
    rectangleShape
};

class Shape
{
private:
    ShapeType type;
    int centreX, centreY;
    int sizeX, sizeY;

public:
    Shape() : type(circleShape), centreX(64), centreY(16), sizeX(5), sizeY(5) {}

    void setType(ShapeType newType)
    {
        type = newType;
    }

    void setCentre(int x, int y)
    {
        centreX = x;
        centreY = y;
    }

    void setSize(int x, int y)
    {
        sizeX = x;
        sizeY = y;
    }

    void draw(C12832 &lcd)
    {
        if (type == circleShape)
            lcd.circle(centreX, centreY, sizeX, 1);
        else if (type == squareShape)
            lcd.rect(centreX - sizeX, centreY - sizeX,
                     centreX + sizeX, centreY + sizeX, 1);
        else
            lcd.rect(centreX - sizeX, centreY - sizeY,
                     centreX + sizeX, centreY + sizeY, 1);
    }

    float area()
    {
        const float pi = 3.14159f;
        if (type == circleShape)
            return pi * sizeX * sizeX;
        if (type == squareShape)
            return (2.0f * sizeX) * (2.0f * sizeX);
        return (2.0f * sizeX) * (2.0f * sizeY);
    }

    float perimeter()
    {
        const float pi = 3.14159f;
        if (type == circleShape)
            return 2.0f * pi * sizeX;
        if (type == squareShape)
            return 8.0f * sizeX;
        return 4.0f * (sizeX + sizeY);
    }

    float aspectRatio()
    {
        if (type == circleShape || type == squareShape)
            return 1.0f;
        return (2.0f * sizeX) / (2.0f * sizeY);
    }
};

void setLEDs(LED &red, LED &green, LED &blue,
             bool redOn, bool greenOn, bool blueOn)
{
    if (redOn) red.on(); else red.off();
    if (greenOn) green.on(); else green.off();
    if (blueOn) blue.on(); else blue.off();
}

void setShapeLEDs(ShapeType type, LED &red, LED &green, LED &blue)
{
    // Red = select point, white = shape menu, then blue/yellow/green by shape.
    if (type == circleShape)
        setLEDs(red, green, blue, false, false, true);
    else if (type == squareShape)
        setLEDs(red, green, blue, true, true, false);
    else
        setLEDs(red, green, blue, false, true, false);
}

int main()
{
    C12832 lcd(D11, D13, D12, D7, D10);
    SamplingPotentiometer xPot(A0, 3.3f, 50.0f);
    SamplingPotentiometer yPot(A1, 3.3f, 50.0f);

    LED redLED(D5);
    LED blueLED(D8);
    LED greenLED(D9);

    InterruptIn upButton(A2);
    InterruptIn downButton(A3);
    InterruptIn fireButton(D4);

    upButton.rise(&upISR);
    downButton.rise(&downISR);
    fireButton.rise(&fireISR);

    ProgramState state = selectPoint;
    ProgramState previousState = (ProgramState)-1;
    Shape shape;
    ShapeType selectedShape = circleShape;
    int cursorX = 64, cursorY = 16;
    int oldX = -1, oldY = -1;
    int oldSizeX = -1, oldSizeY = -1;
    int menuChoice = 0;
    int previousMenuChoice = -1;
    Timer startupTimer;
    Timer updateTimer;
    Timer measurementsTimer;

    lcd.cls();
    setLEDs(redLED, greenLED, blueLED, true, false, false);

    // Allow the first periodic potentiometer samples to arrive before reading them.
    startupTimer.start();
    while (startupTimer.read_ms() < 25) {}
    updateTimer.start();

    while (1)
    {
        bool enteringState = (state != previousState);
        if (enteringState)
            previousState = state;

        uint8_t events;
        core_util_critical_section_enter();
        events = buttonEvents;
        buttonEvents = 0;
        core_util_critical_section_exit();

        switch (state)
        {
            case selectPoint:
                if (updateTimer.read_ms() >= 20)
                {
                    updateTimer.reset();
                    cursorX = 3 + (int)(xPot.getCurrentSampleNorm() * 121.0f);
                    cursorY = 3 + (int)(yPot.getCurrentSampleNorm() * 25.0f);

                    if (cursorX != oldX || cursorY != oldY)
                    {
                        lcd.cls();
                        lcd.locate(0, 0);
                        lcd.printf("Set point: FIRE=select");
                        lcd.line(cursorX - 2, cursorY, cursorX + 2, cursorY, 1);
                        lcd.line(cursorX, cursorY - 2, cursorX, cursorY + 2, 1);
                        oldX = cursorX;
                        oldY = cursorY;
                    }
                }
                if (events & FIRE_EVENT)
                {
                    shape.setCentre(cursorX, cursorY);
                    state = shapeMenu;
                    menuChoice = 0;
                }
                break;

            case shapeMenu:
                setLEDs(redLED, greenLED, blueLED, true, true, true);
                if (events & UP_EVENT)
                    menuChoice = (menuChoice + 2) % 3;
                if (events & DOWN_EVENT)
                    menuChoice = (menuChoice + 1) % 3;

                if (enteringState || menuChoice != previousMenuChoice)
                {
                    lcd.cls();
                    lcd.locate(0, 0);
                    lcd.printf("Choose shape  UP/DOWN");
                    // Build each menu icon from several LCD drawing primitives.
                    // Circle icon: outline with four short rays.
                    lcd.circle(20, 13, 4, 1);
                    lcd.line(20, 7, 20, 5, 1);
                    lcd.line(20, 19, 20, 21, 1);
                    lcd.line(14, 13, 12, 13, 1);
                    lcd.line(26, 13, 28, 13, 1);

                    // Square icon: outer frame, inner window and crossbars.
                    lcd.rect(58, 7, 70, 19, 1);
                    lcd.rect(61, 10, 67, 16, 1);
                    lcd.line(64, 10, 64, 16, 1);
                    lcd.line(61, 13, 67, 13, 1);

                    // Rectangle icon: frame split into three panels.
                    lcd.rect(98, 9, 120, 17, 1);
                    lcd.line(105, 9, 105, 17, 1);
                    lcd.line(113, 9, 113, 17, 1);
                    lcd.locate(8, 22); lcd.printf("Circle");
                    lcd.locate(52, 22); lcd.printf("Square");
                    lcd.locate(94, 22); lcd.printf("Rectangle");
                    if (menuChoice == 0) lcd.rect(4, 6, 36, 30, 1);
                    if (menuChoice == 1) lcd.rect(45, 6, 79, 30, 1);
                    if (menuChoice == 2) lcd.rect(86, 6, 127, 30, 1);
                    previousMenuChoice = menuChoice;
                }

                if (events & FIRE_EVENT)
                {
                    selectedShape = (ShapeType)menuChoice;
                    shape.setType(selectedShape);
                    setShapeLEDs(selectedShape, redLED, greenLED, blueLED);
                    oldSizeX = -1;
                    oldSizeY = -1;
                    state = setSize;
                }
                break;

            case setSize:
                if (updateTimer.read_ms() >= 50)
                {
                    updateTimer.reset();
                    int maxX = cursorX;
                    if (127 - cursorX < maxX) maxX = 127 - cursorX;
                    int maxY = cursorY;
                    if (31 - cursorY < maxY) maxY = 31 - cursorY;

                    int sizeX, sizeY;
                    if (selectedShape == circleShape)
                    {
                        int limit = maxX < maxY ? maxX : maxY;
                        if (limit > 14) limit = 14;
                        if (limit < 2) limit = 2;
                        sizeX = 2 + (int)(xPot.getCurrentSampleNorm() * (limit - 2));
                        sizeY = sizeX;
                    }
                    else if (selectedShape == squareShape)
                    {
                        int limit = maxX < maxY ? maxX : maxY;
                        if (limit > 14) limit = 14;
                        if (limit < 2) limit = 2;
                        sizeX = 2 + (int)(xPot.getCurrentSampleNorm() * (limit - 2));
                        sizeY = sizeX;
                    }
                    else
                    {
                        if (maxX > 50) maxX = 50;
                        if (maxY > 12) maxY = 12;
                        if (maxX < 2) maxX = 2;
                        if (maxY < 2) maxY = 2;
                        sizeX = 2 + (int)(xPot.getCurrentSampleNorm() * (maxX - 2));
                        sizeY = 2 + (int)(yPot.getCurrentSampleNorm() * (maxY - 2));
                    }

                    if (sizeX != oldSizeX || sizeY != oldSizeY)
                    {
                        shape.setSize(sizeX, sizeY);
                        lcd.cls();
                        lcd.locate(0, 0);
                        lcd.printf("Adjust size; FIRE=draw");
                        shape.draw(lcd);
                        oldSizeX = sizeX;
                        oldSizeY = sizeY;
                    }
                }
                if (events & FIRE_EVENT)
                {
                    state = shapeOptions;
                }
                break;

            case shapeOptions:
                if (enteringState)
                {
                    lcd.cls();
                    shape.draw(lcd);
                    lcd.locate(0, 0);
                    lcd.printf("UP: values  DN: new");
                    lcd.locate(0, 24);
                    lcd.printf("FIRE: shape menu");
                }

                if (events & UP_EVENT)
                {
                    lcd.cls();
                    lcd.locate(0, 0); lcd.printf("Area=%.2f px2", shape.area());
                    lcd.locate(0, 8); lcd.printf("Perim=%.2f px", shape.perimeter());
                    lcd.locate(0, 16); lcd.printf("Aspect=%.2f", shape.aspectRatio());
                    lcd.locate(0, 24); lcd.printf("Returning to shape...");
                    measurementsTimer.reset();
                    measurementsTimer.start();
                    state = showMeasurements;
                }
                else if (events & DOWN_EVENT)
                {
                    state = selectPoint;
                    oldX = -1;
                    setLEDs(redLED, greenLED, blueLED, true, false, false);
                }
                else if (events & FIRE_EVENT)
                {
                    state = shapeMenu;
                    menuChoice = (int)selectedShape;
                }
                break;

            case showMeasurements:
                if (measurementsTimer.read_ms() >= 2000)
                {
                    measurementsTimer.stop();
                    state = shapeOptions;
                }
                break;

            default:
                state = selectPoint;
                oldX = -1;
                setLEDs(redLED, greenLED, blueLED, true, false, false);
                break;
        }
    }
}
