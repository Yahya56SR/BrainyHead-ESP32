#include <Arduino.h>
#include <Wire.h>
#include "Face.h"
#include "FaceEmotions.hpp"
#include <base64.hpp> // densaugeo base64 library
#include <ESP32Servo.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <Audio.h>

// ===== Pins =====
#define OLED_SDA_PIN 21
#define OLED_SCL_PIN 22
#define AUDIO_L_DAC_PIN 25
#define AUDIO_R_DAC_PIN 26
#define CAM_RX_PIN 16       // Node32s RX2 ← CAM TX0
#define CAM_TX_PIN 17       // Node32s TX2 → CAM RX0
#define SERVO_XY_PIN 18
#define SERVO_XZ_PIN 19
#define SERVO_YZ_PIN 23
// #define I2S_DOUT 25
// #define I2S_BCLK 33         // 27
// #define I2S_LRC 32          // 26

// ===== Face object =====
Face *face;

// ===== Audio buffer =====
#define AUDIO_BUF_SIZE 1024
uint8_t audioBuf[AUDIO_BUF_SIZE];

// ===== Servo motors =====
Servo neckXY, neckXZ, neckYZ;

// ===== WiFi credentials =====
const char* ssid = "Wokwi-GUEST";
const char* password = "";

// ===== Audio object =====
Audio audio;

// ===== Setup =====
void setup()
{
    Serial.begin(230400); // USB debug
    Serial2.begin(230400, SERIAL_8N1, CAM_RX_PIN, CAM_TX_PIN);

    // OLED init
    Wire.begin(OLED_SDA_PIN, OLED_SCL_PIN);
    face = new Face(128, 64, 40);
    face->RandomBehavior = true;
    face->RandomBlink = true;
    face->RandomLook = true;
    face->Blink.Timer.SetIntervalMillis(3000);

    // Servos init
    neckXY.attach(SERVO_XY_PIN);
    neckXZ.attach(SERVO_XZ_PIN);
    neckYZ.attach(SERVO_YZ_PIN);
    neckXY.write(90);
    neckXZ.write(90);
    neckYZ.write(90);

    // WiFi init
    WiFi.begin(ssid, password);
    while (WiFi.status() != WL_CONNECTED)
    {
        delay(1000);
        Serial.println("Connecting to WiFi...");
    }
    Serial.println("WiFi connected.");

    // I2S init
    // audio.setPinout(I2S_BCLK, I2S_LRC, I2S_DOUT);

    Serial.println("Node32s ready: listening for commands.");
    Serial.println("Commands: show:emotion; say:base64data; move:servo_id,pos,speed; look:x,y; blink;");
    Serial.println("Emotions: normal, angry, glee, happy, sad, worried, focused, annoyed, surprised, skeptic, frustrated, unimpressed, sleepy, suspicious, squint, furious, scared, awe");
}

// ===== Helper: play raw PCM (8‑bit) on DAC =====
void playPCM(uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; i++)
    {
        dacWrite(25, data[i]);  // Left channel
        dacWrite(26, data[i]);  // Right channel
        delayMicroseconds(125); // 8kHz sample rate
    }
}

// ===== Helper: parse move commands =====
void handleMoveCommand(const String &cmd)
{
    // Format: move:servo_id,position,speed;
    String args = cmd.substring(5); // strip "move:"
    int firstComma = args.indexOf(',');
    int secondComma = args.indexOf(',', firstComma + 1);
    int thirdComma = args.indexOf(',', secondComma + 1);

    if (firstComma < 0 || secondComma < 0)
        return;

    String id = args.substring(0, firstComma);
    int pos = args.substring(firstComma + 1, secondComma).toInt();
    String speedStr = args.substring(secondComma + 1, thirdComma);
    int delayTime = args.substring(thirdComma + 1).toInt();

    // Map speed string to delay per step
    int stepDelay = 5; // default fast
    if (speedStr == "slow")
        stepDelay = 20;
    else if (speedStr == "medium")
        stepDelay = 10;
    else if (speedStr == "fast")
        stepDelay = 5;

    Servo *targetServo = nullptr;
    int minRange = 0, maxRange = 180;

    if (id == "neckXY")
    {
        targetServo = &neckXY;
        minRange = 30;
        maxRange = 150;
    }
    else if (id == "neckXZ")
    {
        targetServo = &neckXZ;
        minRange = 60;
        maxRange = 120;
    }
    else if (id == "neckYZ")
    {
        targetServo = &neckYZ;
        minRange = 60;
        maxRange = 120;
    }

    if (targetServo)
    {
        pos = constrain(pos, minRange, maxRange);
        int current = targetServo->read();
        int step = (pos > current) ? 1 : -1;
        for (int a = current; a != pos; a += step)
        {
            targetServo->write(a);
            delay(stepDelay); // speed control
        }
        targetServo->write(pos);
        Serial.printf("Moved %s to %d (%s)\n", id.c_str(), pos, speedStr.c_str());
    }
    delay(delayTime);
}

// ===== Helper: parse look commands =====
void handleLookCommand(const String &cmd)
{
    // Format: look:x,y;
    String args = cmd.substring(5); // strip "look:"
    int firstComma = args.indexOf(',');
    int secondComma = args.indexOf(',', firstComma + 1);

    if (firstComma < 0 || secondComma < 0)
        return;

    float x = args.substring(0, firstComma).toFloat();
    float y = args.substring(firstComma + 1, secondComma).toFloat();
    int delayTime = args.substring(secondComma + 1).toInt();

    // Constrain values to valid range (-1.0 to 1.0)
    x = constrain(x, -1.0, 1.0);
    y = constrain(y, -1.0, 1.0);

    face->Look.LookAt(x, y);
    Serial.printf("Eyes looking at: x=%.2f, y=%.2f\n", x, y);
    delay(delayTime);
}

// ===== Helper: parse blink commands =====
void handleBlinkCommand(String &cmd)
{
    String args = cmd.substring(6); // strip "blink:"
    int commaPos = args.indexOf(',');
    if (commaPos < 0) return;
    int delayTime = args.substring(0, commaPos).toInt();
    face->DoBlink();
    Serial.println("Eyes blinked");
    delay(delayTime);
}

// ===== Helper: parse say commands =====
void handleSayCommand(const String &cmd)
{
    String args = cmd.substring(4); // strip: "say:"
    int firstComma = args.indexOf(",");
    int secondComma = args.indexOf(",", firstComma + 1);

    if (firstComma < 0 || secondComma < 0) return;

    String b64 = args.substring(0, firstComma);
    String lang = args.substring(firstComma + 1, secondComma);
    int delayTime = args.substring(secondComma + 1).toInt();

    // playLongText(text, lang);
    // Decode base64 into audioBuf
    int decodedLen = decode_base64_length((unsigned char *)b64.c_str(), b64.length());
    if (decodedLen > AUDIO_BUF_SIZE)
        decodedLen = AUDIO_BUF_SIZE;

    decode_base64((unsigned char *)b64.c_str(), b64.length(), audioBuf);

    // Play it
    playPCM(audioBuf, decodedLen);

    Serial.println("Played audio chunk");
    delay(delayTime);
}

// ===== Loop =====
void loop()
{
    // Update OLED eyes
    face->Update();
    audio.loop();

    // Handle incoming commands
    if (Serial2.available())
    {
        String cmd = Serial2.readStringUntil('\n');
        cmd.trim();
        // remove literal EOL sequences like "\n" or "\r" that may be encoded in the input
        cmd.replace("\\r\\n", "");
        cmd.replace("\\n", "");
        cmd.replace("\\r", "");

        Serial.println("Received command: " + cmd);

        if (cmd.startsWith("show:"))
        {
            String emo = cmd.substring(5);
            if (emo == "normal")
                face->Expression.GoTo_Normal();
            else if (emo == "angry")
                face->Expression.GoTo_Angry();
            else if (emo == "glee")
                face->Expression.GoTo_Glee();
            else if (emo == "happy")
                face->Expression.GoTo_Happy();
            else if (emo == "sad")
                face->Expression.GoTo_Sad();
            else if (emo == "worried")
                face->Expression.GoTo_Worried();
            else if (emo == "focused")
                face->Expression.GoTo_Focused();
            else if (emo == "annoyed")
                face->Expression.GoTo_Annoyed();
            else if (emo == "surprised")
                face->Expression.GoTo_Surprised();
            else if (emo == "skeptic")
                face->Expression.GoTo_Skeptic();
            else if (emo == "frustrated")
                face->Expression.GoTo_Frustrated();
            else if (emo == "unimpressed")
                face->Expression.GoTo_Unimpressed();
            else if (emo == "sleepy")
                face->Expression.GoTo_Sleepy();
            else if (emo == "suspicious")
                face->Expression.GoTo_Suspicious();
            else if (emo == "squint")
                face->Expression.GoTo_Squint();
            else if (emo == "furious")
                face->Expression.GoTo_Furious();
            else if (emo == "scared")
                face->Expression.GoTo_Scared();
            else if (emo == "awe")
                face->Expression.GoTo_Awe();
            else
                face->Expression.GoTo_Normal();
            Serial.println("OLED face updated: " + emo);
        }

        else if (cmd.startsWith("say:"))
        {
            String b64 = cmd.substring(4);
            int decodedLen = decode_base64_length((unsigned char *)b64.c_str(), b64.length());
            if (decodedLen > AUDIO_BUF_SIZE)
                decodedLen = AUDIO_BUF_SIZE;
            decode_base64((unsigned char *)b64.c_str(), b64.length(), audioBuf);
            playPCM(audioBuf, decodedLen);
            Serial.println("Played audio chunk");
        }

        else if (cmd.startsWith("move:"))
        {
            handleMoveCommand(cmd);
        }

        else if (cmd.startsWith("look:"))
        {
            handleLookCommand(cmd);
        }

        else if (cmd == "blink")
        {
            handleBlinkCommand(cmd);
        }
    }

    if (Serial.available())
    {
        String cmd = Serial.readStringUntil('\n');
        cmd.trim();

        Serial.println("Received command: " + cmd);

        if (cmd.startsWith("show:"))
        {
            String emo = cmd.substring(5);
            if (emo == "normal")
                face->Expression.GoTo_Normal();
            else if (emo == "angry")
                face->Expression.GoTo_Angry();
            else if (emo == "glee")
                face->Expression.GoTo_Glee();
            else if (emo == "happy")
                face->Expression.GoTo_Happy();
            else if (emo == "sad")
                face->Expression.GoTo_Sad();
            else if (emo == "worried")
                face->Expression.GoTo_Worried();
            else if (emo == "focused")
                face->Expression.GoTo_Focused();
            else if (emo == "annoyed")
                face->Expression.GoTo_Annoyed();
            else if (emo == "surprised")
                face->Expression.GoTo_Surprised();
            else if (emo == "skeptic")
                face->Expression.GoTo_Skeptic();
            else if (emo == "frustrated")
                face->Expression.GoTo_Frustrated();
            else if (emo == "unimpressed")
                face->Expression.GoTo_Unimpressed();
            else if (emo == "sleepy")
                face->Expression.GoTo_Sleepy();
            else if (emo == "suspicious")
                face->Expression.GoTo_Suspicious();
            else if (emo == "squint")
                face->Expression.GoTo_Squint();
            else if (emo == "furious")
                face->Expression.GoTo_Furious();
            else if (emo == "scared")
                face->Expression.GoTo_Scared();
            else if (emo == "awe")
                face->Expression.GoTo_Awe();
            else
                face->Expression.GoTo_Normal();
            face->Update();
            Serial.println("OLED face updated: " + emo);
        }

        else if (cmd.startsWith("say:"))
        {
            handleSayCommand(cmd);
        }

        else if (cmd.startsWith("move:"))
        {
            handleMoveCommand(cmd);
        }

        else if (cmd.startsWith("look:"))
        {
            handleLookCommand(cmd);
        }

        else if (cmd == "blink")
        {
            handleBlinkCommand(cmd);
        }
    }
}