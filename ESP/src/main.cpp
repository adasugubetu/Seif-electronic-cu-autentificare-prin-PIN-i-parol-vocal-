#include <Arduino.h>
#include <I2S.h>
#include <math.h>

#include "audio_model.h" 

#define PIN_MIC_SCK 6
#define PIN_MIC_WS  4
#define PIN_MIC_SD  5

const uint32_t SAMPLE_RATE_HZ = 16000;
const size_t CLIP_SAMPLES = 16000; // 1 secundă de istoric audio continuu
const int FRAME_LEN = 400;         
const int HOP = 160;               // 10 ms per cadru
const int FFT_LEN = 512;
const int N_BANDS = 10;

// Buffere alocate în RAM
int16_t raw_audio_buffer[CLIP_SAMPLES]; 
float hanning_window[FRAME_LEN];
float flattened_features[KW_INPUT_DIM]; 

void init_hanning_window() {
    for (int i = 0; i < FRAME_LEN; i++) {
        hanning_window[i] = 0.5f * (1.0f - cosf(2.0f * M_PI * i / (FRAME_LEN - 1)));
    }
}

// Filtru de siguranță: blochează execuția până când microfonul dă un eșantion 100% real
int32_t read_sample_safe() {
    while (true) {
        int32_t sample = I2S.read();
        if (sample != 0 && sample != -1) {
            return sample;
        }
    }
}

// Algoritmul FFT pe 512 puncte
void fft512(float* real, float* imag) {
    int j = 0;
    for (int i = 0; i < FFT_LEN; i++) {
        if (i < j) {
            float temp = real[i]; real[i] = real[j]; real[j] = temp;
            temp = imag[i]; imag[i] = imag[j]; imag[j] = temp;
        }
        int m = FFT_LEN / 2;
        while (m >= 2 && j >= m) { j -= m; m /= 2; }
        j += m;
    }
    for (int len = 2; len <= FFT_LEN; len <<= 1) {
        float ang = 2.0f * M_PI / len;
        float wlen_real = cosf(ang);
        float wlen_imag = -sinf(ang); 
        for (int i = 0; i < FFT_LEN; i += len) {
            float w_real = 1.0f; float w_imag = 0.0f;
            int half = len / 2;
            for (int k = 0; k < half; k++) {
                int u_idx = i + k; int v_idx = i + k + half;
                float u_real = real[u_idx]; float u_imag = imag[u_idx];
                float v_real = real[v_idx] * w_real - imag[v_idx] * w_imag;
                float v_imag = real[v_idx] * w_imag + imag[v_idx] * w_real;
                real[u_idx] = u_real + v_real; imag[u_idx] = u_imag + v_imag;
                real[v_idx] = u_real - v_real; imag[v_idx] = u_imag - v_imag;
                float next_w_real = w_real * wlen_real - w_imag * wlen_imag;
                w_imag = w_real * wlen_imag + w_imag * wlen_real; w_real = next_w_real;
            }
        }
    }
}

// Extragere caracteristici spectrale în timp real
void extract_features() {
    int frame_idx = 0;
    float fft_real[FFT_LEN];
    float fft_imag[FFT_LEN];
    float mag2[257];
    int bins_per_band = 257 / N_BANDS;

    for (int start = 0; start <= (int)CLIP_SAMPLES - FRAME_LEN; start += HOP) {
        for (int i = 0; i < FFT_LEN; i++) {
            if (i < FRAME_LEN) {
                fft_real[i] = ((float)raw_audio_buffer[start + i] / 32768.0f) * hanning_window[i];
            } else {
                fft_real[i] = 0.0f;
            }
            fft_imag[i] = 0.0f;
        }

        fft512(fft_real, fft_imag);

        for (int i = 0; i < 257; i++) {
            mag2[i] = (fft_real[i] * fft_real[i]) + (fft_imag[i] * fft_imag[i]);
        }

        for (int b = 0; b < N_BANDS; b++) {
            int b0 = b * bins_per_band;
            int b1 = (b < N_BANDS - 1) ? (b + 1) * bins_per_band : 257;
            float sum = 0.0f;
            for (int bin = b0; bin < b1; bin++) { sum += mag2[bin]; }
            float mean_p = sum / (float)(b1 - b0);
            mean_p += 1e-10f; 
            flattened_features[frame_idx * N_BANDS + b] = 10.0f * log10f(mean_p);
        }
        frame_idx++;
    }
}

// Forward Pass rețea MLP
float predict_hello(float* features) {
    float hidden_layer[KW_HIDDEN_DIM];
    for (size_t i = 0; i < KW_HIDDEN_DIM; i++) {
        float neuron_sum = kw_b0[i];
        for (size_t j = 0; j < KW_INPUT_DIM; j++) {
            neuron_sum += features[j] * kw_W0[i * KW_INPUT_DIM + j];
        }
        hidden_layer[i] = (neuron_sum > 0.0f) ? neuron_sum : 0.0f; 
    }
    float logit = kw_b1[0]; 
    for (size_t i = 0; i < KW_HIDDEN_DIM; i++) { logit += hidden_layer[i] * kw_W1[i]; }
    return 1.0f / (1.0f + expf(-logit)); 
}

void setup() {
  Serial.begin(115200);
  delay(2000);
  init_hanning_window();
  
  // Resetăm bufferul cu liniște la pornire
  memset(raw_audio_buffer, 0, sizeof(raw_audio_buffer));

  I2S.setAllPins(PIN_MIC_SCK, PIN_MIC_WS, PIN_MIC_SD, -1, -1);
  if (!I2S.begin(I2S_PHILIPS_MODE, SAMPLE_RATE_HZ, 32)) {
    Serial.println("[-] EROARE I2S!");
    while (1);
  }

  Serial.println("==================================================");
  Serial.println("[+] MODUL STREAMING AUDIO NEÎNCETAT PORNIT!");
  Serial.println("[+] Nu mai există ferestre blocate. Strigă 'HELLO'!");
  Serial.println("==================================================");
}

int loop_counter = 0;

void loop() {
  int16_t chunk_samples[HOP];

  // 1. Citim continuu un cadru mic de 10ms (160 eșantioane reale filtrat)
  for (int i = 0; i < HOP; i++) {
      int32_t sample = read_sample_safe();
      chunk_samples[i] = (int16_t)(sample >> 16); // Aliniere pe 16 biți exact ca în lab
  }

  // 2. Împingem istoricul secundei audio spre stânga și adăugăm noul cadru la final
  memmove(raw_audio_buffer, raw_audio_buffer + HOP, (CLIP_SAMPLES - HOP) * sizeof(int16_t));
  memcpy(raw_audio_buffer + (CLIP_SAMPLES - HOP), chunk_samples, HOP * sizeof(int16_t));

  loop_counter++;
  
  // 3. Rulăm rețeaua neuronală o dată la 15 cadre (~150 ms) pe istoricul acumulat
  // Acest pas se face instant și lasă mufa USB a Mac-ului perfect conectată
  if (loop_counter >= 15) {
      loop_counter = 0;

      extract_features();

      // Standardizare Z-Score cu parametrii din laborator
      for (size_t i = 0; i < KW_INPUT_DIM; i++) {
          flattened_features[i] = (flattened_features[i] - kw_mu[i]) * kw_sigma_inv[i];
      }

      // Calculăm probabilitatea rețelei
      float probabilitate = predict_hello(flattened_features);

      // Afișăm în Serial Monitor doar dacă rețeaua simte o potrivire clară
      if (probabilitate > 0.15f) {
          Serial.printf("[AI] Potrivire curentă cu șablonul 'HELLO': %.4f\n", probabilitate);
      }

      // Pragul oficial (Când fereastra glisantă prinde cuvântul întreg, probabilitatea va sări sus)
      if (probabilitate > 0.75f) {
          Serial.println("\n=========================================");
          Serial.println("[!!!] DETECȚIE REUȘITĂ: S-A AUZIT CUVÂNTUL 'HELLO' [!!!]");
          Serial.println("=========================================\n");
          
          // Resetăm bufferul după succes ca să nu redeschizi ușa instantaneu
          memset(raw_audio_buffer, 0, sizeof(raw_audio_buffer));
          delay(1500); 
      }
  }
}