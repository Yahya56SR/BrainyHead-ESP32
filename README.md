# BrainyHead ESP32 Project

ESP32 NODE32S project for multimedia processing and streaming with the following hardware components:

## Hardware Components

### DFPlayer Mini (Audio Playback)
- **Serial**: UART2 (GPIO16: RX, GPIO17: TX)
- **Library**: DFRobotDFPlayerMini
- **Purpose**: Audio playback functionality

### OLED Display (0.9" 128x64 I²C)
- **I2C**: GPIO21 (SDA), GPIO22 (SCL)
- **Address**: 0x3C
- **Library**: Adafruit SSD1306 + Adafruit GFX
- **Purpose**: Face display and status information

### OV7670 Camera (Video Capture)
- **I2C**: GPIO12 (SIOC), GPIO13 (SIOD)
- **Data Pins**: GPIO23-39 (D0-D7)
- **Control Pins**: GPIO14 (VSYNC), GPIO27 (HREF), GPIO28 (PCLK), GPIO32 (XCLK)
- **Library**: Adafruit OV7670
- **Purpose**: Video capture and image processing

### INMP441 Microphone (Audio Capture)
- **I2S**: GPIO15 (WS), GPIO14 (SCK), GPIO32 (SD)
- **Purpose**: Audio input and voice processing

## Communication
- **WebSocket Client**: Real-time streaming and command reception
- **Library**: ArduinoWebsockets

## PlatformIO Configuration

The project is configured for ESP32 NODE32S with the following settings:
- **Platform**: Espressif32
- **Board**: nodemcu-32s
- **Framework**: Arduino
- **Monitor Speed**: 115200

## Build Flags
- `-DBOARD_HAS_PSRAM`: Enable PSRAM support
- `-mfix-esp32-psram-cache-issue`: Fix PSRAM cache issues

## Setup Instructions

1. **Hardware Connections**: Connect all components according to the pin definitions in `src/main.cpp`
2. **WiFi Configuration**: Update `ssid` and `password` variables in `src/main.cpp`
3. **WebSocket Server**: Update `websocket_server` URL in `src/main.cpp`
4. **Build Project**: Use PlatformIO to build and upload the project

## Project Structure

```
├── src/
│   └── main.cpp          # Main application code
├── lib/                  # PlatformIO libraries
├── include/              # Header files
├── test/                 # Test files
└── platformio.ini        # Project configuration
```

## Next Steps

This setup provides the foundation for implementing:
- Audio playback and recording
- Video capture and streaming
- OLED display management
- WebSocket communication
- Real-time data processing

The basic initialization code is in place, ready for functional implementation.