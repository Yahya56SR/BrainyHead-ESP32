#include <Arduino.h>
#include <Wire.h>
#include "Face.h"
#include "FaceEmotions.hpp"
#include <base64.hpp> // densaugeo base64 library
#include <ESP32Servo.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <U8g2lib.h>

// ===== Pins =====
#define OLED_SDA_PIN 21
#define OLED_SCL_PIN 22
#define AUDIO_L_DAC_PIN 25
#define AUDIO_R_DAC_PIN 26
#define CAM_RX_PIN 16 // Node32s RX2 ← CAM TX0
#define CAM_TX_PIN 17 // Node32s TX2 → CAM RX0
#define SERVO_XY_PIN 18
#define SERVO_XZ_PIN 19
#define SERVO_YZ_PIN 23
#define JOYSTICK_VERT 34
#define JOYSTICK_HORZ 35
#define JOYSTICK_SW 32

// ===== Face object =====
Face *face;

// ===== Audio buffer =====
#define AUDIO_BUF_SIZE 1024
uint8_t audioBuf[AUDIO_BUF_SIZE];

// ===== Servo motors =====
Servo neck_Y, neck_Z;

// ===== WiFi credentials =====
const char *ssid = "";
const char *password = "";

// ===== WiFi setup mode =====
bool wifiSetupMode = false;

enum WiFiSetupState
{
    SCANNING,
    SELECTING_NETWORK,
    ENTERING_PASSWORD,
    CONNECTING,
    ERROR_RETRY,
    NO_NETWORKS
};

WiFiSetupState wifiState = SCANNING;

String networks[20];
int networkCount = 0;
int selectedNetwork = 0;
String passwordInput = "";
int passwordIndex = 0;
String charset = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789!@#$%^&*()_+-=[]{}|;':\",./<>?`~ ";
int charsetIndex = 0;

// ===== Setup =====
void setup()
{
    Serial.begin(230400); // USB debug
    Serial2.begin(230400, SERIAL_8N1, CAM_RX_PIN, CAM_TX_PIN);

    // Joystick init
    pinMode(JOYSTICK_VERT, INPUT);
    pinMode(JOYSTICK_HORZ, INPUT);
    pinMode(JOYSTICK_SW, INPUT_PULLUP);

    // OLED init
    Wire.begin(OLED_SDA_PIN, OLED_SCL_PIN);
    face = new Face(128, 64, 40);
    face->RandomBehavior = true;
    face->RandomBlink = true;
    face->RandomLook = true;
    face->Blink.Timer.SetIntervalMillis(3000);

    // Servos init
    neck_Y.attach(SERVO_XY_PIN);
    neck_Z.attach(SERVO_XZ_PIN);
    neck_Y.write(90);
    neck_Z.write(90);

    // WiFi init
    WiFi.begin(ssid, password);
    int attempts = 0;
    while (WiFi.status() != WL_CONNECTED && attempts < 10)
    {
        delay(1000);
        Serial.println("Connecting to WiFi...");
        attempts++;
    }
    if (WiFi.status() == WL_CONNECTED)
    {
        Serial.println("WiFi connected.");
    }
    else
    {
        Serial.println("WiFi connection failed. Entering setup mode.");
        wifiSetupMode = true;
    }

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

    if (id == "neck_Y")
    {
        targetServo = &neck_Y;
        minRange = 30;
        maxRange = 150;
    }
    else if (id == "neck_Z")
    {
        targetServo = &neck_Z;
        minRange = 60;
        maxRange = 120;
    }
    else
    {
        Serial.println("The motor ID specified does not exist.");
        return;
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
    if (commaPos < 0)
        return;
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

    if (firstComma < 0 || secondComma < 0)
        return;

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

// ===== WiFi Setup Handler =====
void handleWifiSetup()
{
    static unsigned long lastUpdate = 0;
    if (millis() - lastUpdate < 200)
        return; // Update every 200ms
    lastUpdate = millis();

    switch (wifiState)
    {
    case SCANNING:
    {
        u8g2.clearBuffer();
        u8g2.setFont(u8g2_font_6x10_tf);
        u8g2.drawStr(0, 10, "Scanning WiFi...");
        u8g2.sendBuffer();

        networkCount = WiFi.scanNetworks();
        if (networkCount == 0)
        {
            wifiState = NO_NETWORKS;
        }
        else
        {
            for (int i = 0; i < networkCount; i++)
            {
                networks[i] = WiFi.SSID(i);
                if (WiFi.encryptionType(i) != WIFI_AUTH_OPEN)
                {
                    networks[i] += " (P)";
                }
                else
                {
                    networks[i] += " (O)";
                }
            }
            wifiState = SELECTING_NETWORK;
        }
        break;
    }
    case SELECTING_NETWORK:
    {
        u8g2.clearBuffer();
        u8g2.setFont(u8g2_font_6x10_tf);
        for (int i = 0; i < min(4, networkCount); i++)
        {
            int index = selectedNetwork + i;
            if (index < networkCount)
            {
                String line = (i == 0 ? "> " : "  ") + networks[index];
                u8g2.drawStr(0, 10 + i * 10, line.c_str());
            }
        }
        u8g2.sendBuffer();

        int vert = analogRead(JOYSTICK_VERT);
        if (vert > 3000)
        { // up
            selectedNetwork--;
            if (selectedNetwork < 0)
                selectedNetwork = networkCount - 1;
        }
        else if (vert < 1000)
        { // down
            selectedNetwork++;
            if (selectedNetwork >= networkCount)
                selectedNetwork = 0;
        }

        if (digitalRead(JOYSTICK_SW) == LOW)
        { // select
            String ssid = WiFi.SSID(selectedNetwork);
            if (WiFi.encryptionType(selectedNetwork) != WIFI_AUTH_OPEN)
            {
                wifiState = ENTERING_PASSWORD;
                passwordInput = "";
                passwordIndex = 0;
                charsetIndex = 0;
            }
            else
            {
                WiFi.begin(ssid.c_str(), "");
                wifiState = CONNECTING;
            }
        }
        break;
    }
    case ENTERING_PASSWORD:
    {
        u8g2.clearBuffer();
        u8g2.setFont(u8g2_font_6x10_tf);
        u8g2.drawStr(0, 10, "Enter Password:");
        String displayPass = "";
        for (int i = 0; i < passwordInput.length(); i++)
            displayPass += "*";
        displayPass += charset[charsetIndex];
        u8g2.drawStr(0, 20, displayPass.c_str());
        u8g2.sendBuffer();

        int horz = analogRead(JOYSTICK_HORZ);
        if (horz > 3000)
        { // right
            charsetIndex++;
            if (charsetIndex >= charset.length())
                charsetIndex = 0;
        }
        else if (horz < 1000)
        { // left
            charsetIndex--;
            if (charsetIndex < 0)
                charsetIndex = charset.length() - 1;
        }

        int vert = analogRead(JOYSTICK_VERT);
        if (vert > 3000)
        { // up, add char
            passwordInput += charset[charsetIndex];
            passwordIndex = passwordInput.length();
        }
        else if (vert < 1000)
        { // down, backspace
            if (passwordInput.length() > 0)
            {
                passwordInput.remove(passwordInput.length() - 1);
                passwordIndex = passwordInput.length();
            }
        }

        if (digitalRead(JOYSTICK_SW) == LOW)
        { // enter
            WiFi.begin(WiFi.SSID(selectedNetwork).c_str(), passwordInput.c_str());
            wifiState = CONNECTING;
        }
        break;
    }
    case CONNECTING:
    {
        static unsigned long connectStart = 0;
        if (connectStart == 0)
            connectStart = millis();

        u8g2.clearBuffer();
        u8g2.setFont(u8g2_font_6x10_tf);
        u8g2.drawStr(0, 10, "Connecting...");
        u8g2.sendBuffer();

        if (WiFi.status() == WL_CONNECTED)
        {
            wifiSetupMode = false;
            Serial.println("WiFi connected.");
            Serial2.println("use:" + String(WiFi.SSID(selectedNetwork).c_str()) + "," + passwordInput.c_str());
            connectStart = 0;
        }
        else if (WiFi.status() == WL_CONNECT_FAILED || WiFi.status() == WL_NO_SSID_AVAIL || millis() - connectStart > 10000)
        {
            wifiState = ERROR_RETRY;
            connectStart = 0;
        }
        break;
    }
    case ERROR_RETRY:
    {
        u8g2.clearBuffer();
        u8g2.setFont(u8g2_font_6x10_tf);
        u8g2.drawStr(0, 10, "Incorrect Password");
        u8g2.drawStr(0, 20, "Retry?");
        u8g2.sendBuffer();

        if (digitalRead(JOYSTICK_SW) == LOW)
        {
            wifiState = ENTERING_PASSWORD;
        }
        break;
    }
    case NO_NETWORKS:
    {
        u8g2.clearBuffer();
        u8g2.setFont(u8g2_font_6x10_tf);
        u8g2.drawStr(0, 10, "Wi-Fi connection required!");
        u8g2.drawStr(0, 20, "No Available WiFi in this zone");
        u8g2.sendBuffer();
        break;
    }
    }
}

// ===== Loop =====
void loop()
{

    if (wifiSetupMode)
    {
        handleWifiSetup();
    }
    else
    {
        // Update OLED eyes
        face->Update();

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
}