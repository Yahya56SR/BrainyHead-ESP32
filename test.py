import asyncio
import websockets
import base64
import json
import pyttsx3
from pydub import AudioSegment


async def test_websocket():
    uri = "ws://localhost:8000/ws/brain"
    async with websockets.connect(uri) as websocket:
        # Load and encode test.png
        with open("test.jpg", "rb") as f:
            image_bytes = f.read()
        image_b64 = base64.b64encode(image_bytes).decode("utf-8")

        # Dummy audio bytes (replace with actual audio file if needed)
        engine = pyttsx3.init()
        engine.save_to_file("Hello robot! Work around the room!", "test.wav")
        engine.runAndWait()
        # Convert WAV to PCM 16-bit mono 16kHz
        audio = AudioSegment.from_wav("test.wav")
        audio = audio.set_frame_rate(16000).set_channels(1).set_sample_width(2)
        audio_bytes = audio.raw_data
        audio_b64 = base64.b64encode(audio_bytes).decode("utf-8")

        # Send data
        data = {"audio": audio_b64, "video": image_b64}
        await websocket.send(json.dumps(data))

        # Receive response
        response = await websocket.recv()
        # print(response)
        print("Received:")
        parsed_response = json.loads(response)
        print("Commands:")
        for command in parsed_response["commands"]:
            print(command)
        print("Script:")
        print(parsed_response["script"])


asyncio.run(test_websocket())
