import sounddevice as sd
from scipy.io.wavfile import write
import os
import random
import time

# --- SETĂRI ---
RATE = 16000     
RECORD_SECONDS = 1.5  # Am mărit la 1.5 secunde ca să prindem tot cuvântul sigur!
CHANNELS = 1

NUM_HELLO_SAMPLES = 20
NUM_OTHER_SAMPLES = 20

DIRECTORIES = [
    "dataset/train/hello",
    "dataset/train/other",
    "dataset/test/hello",
    "dataset/test/other"
]

def setup_folders():
    for d in DIRECTORIES:
        os.makedirs(d, exist_ok=True)

def record_audio(filename):
    myrecording = sd.rec(int(RECORD_SECONDS * RATE), samplerate=RATE, channels=CHANNELS, dtype='int16')
    sd.wait()  
    write(filename, RATE, myrecording)

def main():
    setup_folders()
    print("=== Generator Dataset V3 (Cu Sincronizare) ===")
    
    # --- Secțiunea 'HELLO' ---
    print(f"\nUrmează {NUM_HELLO_SAMPLES} mostre 'HELLO'.")
    input("Apasă ENTER când ești gata...")
    
    for i in range(NUM_HELLO_SAMPLES):
        print(f"\n[{i+1}/{NUM_HELLO_SAMPLES}] Fii gata...")
        time.sleep(0.5) 
        print("🔴 VORBEȘTE ACUM! ('Hello')") # Acum știi exact când a pornit microfonul
        
        split = "train" if random.random() < 0.8 else "test"
        filename = f"dataset/{split}/hello/hello_{int(time.time())}.wav"
        
        record_audio(filename)
        print("🟢 Salvat.")

    # --- Secțiunea 'OTHER' ---
    print(f"\nUrmează {NUM_OTHER_SAMPLES} mostre 'OTHER'.")
    input("Apasă ENTER când ești gata...")
    
    for i in range(NUM_OTHER_SAMPLES):
        print(f"\n[{i+1}/{NUM_OTHER_SAMPLES}] Fii gata...")
        time.sleep(0.5)
        print("🔴 VORBEȘTE ACUM! (Zgomot/Alt cuvânt)")
        
        split = "train" if random.random() < 0.8 else "test"
        filename = f"dataset/{split}/other/other_{int(time.time())}.wav"
        
        record_audio(filename)
        print("🟢 Salvat.")

    print("\nDataset generat! Verifică noile fișiere .wav.")

if __name__ == "__main__":
    main()