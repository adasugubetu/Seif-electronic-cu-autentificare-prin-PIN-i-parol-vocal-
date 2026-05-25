#ifndef F_CPU
#define F_CPU 16000000UL // Modifică la 12000000UL dacă placa ta e tactată diferit
#endif

#include <avr/io.h>
#include <util/delay.h>
#include <avr/interrupt.h>
#include <string.h>
#include <stdbool.h>

// --- SETĂRI I2C & LCD ---
#define LCD_ADDRESS         0x27
#define LCD_BACKLIGHT       0x08
#define LCD_ENABLE          0x04
#define LCD_REGISTER_SELECT 0x01
#define LCD_CLEAR_DISPLAY   0x01
#define LCD_SET_DDRAM_ADDR  0x80
#define F_SCL               100000UL 
#define TWBR_VAL            ((F_CPU / F_SCL - 16) / 2)

// --- DEFINIȚII PINI ---
#define RED_LED    PC1 
#define GREEN_LED  PC2
#define BUZZER_PIN PB1   // Pin 9
#define SERVO_PIN  PB0   // Pin 8

// --- VARIABILE GLOBALE ---
const char PAROLA_CORECTA[] = "123A";
char parola_introdusa[5] = ""; 
uint8_t index_parola = 0;
bool seif_deschis = false;

volatile uint16_t servo_pulse_width = 1000; // Start la 0 grade (1000 us)
volatile uint16_t timer_ticks = 0;

// Matricea Keypad-ului
const char keyMap[4][4] = {
  {'D', 'C', 'B', 'A'},
  {'#', '9', '6', '3'},
  {'0', '8', '5', '2'},
  {'*', '7', '4', '1'}
};


// ================= FUNCȚII SERVO (SOFTWARE PWM TIMER 0) =================
void init_timer0_servo() {
    TCCR0A = (1 << WGM01); // Mod CTC
    TCCR0B = (1 << CS01);  // Prescaler 8
    OCR0A = 19;            // Întrerupere la fiecare 10 microsecunde
    TIMSK0 |= (1 << OCIE0A); 
}

ISR(TIMER0_COMPA_vect) {
    timer_ticks += 10; 
    if (timer_ticks >= servo_pulse_width) {
        PORTB &= ~(1 << SERVO_PIN); 
    }
    if (timer_ticks >= 20000) { // Ciclu complet de 50Hz (20ms)
        PORTB |= (1 << SERVO_PIN); 
        timer_ticks = 0;           
    }
}

void set_servo_angle(uint8_t angle) {
    if (angle > 180) angle = 180;
    servo_pulse_width = 1000 + ((uint32_t)angle * 1000) / 180;
}


// ================= FUNCȚII MICROFON (ADC) =================
void adc_init() {
    ADMUX = (1 << REFS0); // Referință AVCC (5V), Canal 0 (PC0)
    ADCSRA = (1 << ADEN) | (1 << ADPS2) | (1 << ADPS1) | (1 << ADPS0); // Prescaler 128
}

uint16_t adc_read() {
    ADCSRA |= (1 << ADSC);
    while (ADCSRA & (1 << ADSC));
    return ADC;
}


// ================= FUNCȚII LCD & I2C =================
void twi_init(void) { TWBR = (uint8_t)TWBR_VAL; TWSR &= ~((1 << TWPS0) | (1 << TWPS1)); TWCR = 0; }
void twi_start(void) { TWCR = (1 << TWINT) | (1 << TWSTA) | (1 << TWEN); while (!(TWCR & (1 << TWINT))); }
void twi_write(uint8_t data) { TWDR = data; TWCR = (1 << TWINT) | (1 << TWEN); while (!(TWCR & (1 << TWINT))); }
void twi_stop(void) { TWCR = (1 << TWINT) | (1 << TWSTO) | (1 << TWEN); }

void i2c_write_byte(uint8_t data) { twi_start(); twi_write(LCD_ADDRESS << 1); twi_write(data | LCD_BACKLIGHT); twi_stop(); }
void lcd_write_nibble(uint8_t nibble) { i2c_write_byte(nibble | LCD_ENABLE); _delay_us(1); i2c_write_byte(nibble & ~LCD_ENABLE); _delay_us(50); }
void lcd_write_byte(uint8_t data, uint8_t mode) { lcd_write_nibble((data & 0xF0) | mode); lcd_write_nibble(((data << 4) & 0xF0) | mode); }
void lcd_command(uint8_t command) { lcd_write_byte(command, 0); if (command == LCD_CLEAR_DISPLAY) _delay_ms(2); else _delay_us(40); }
void lcd_data(uint8_t data) { lcd_write_byte(data, LCD_REGISTER_SELECT); _delay_us(40); }

void lcd_init(void) {
    twi_init(); _delay_ms(50);
    lcd_write_nibble(0x30); _delay_ms(5); lcd_write_nibble(0x30); _delay_us(150);
    lcd_write_nibble(0x30); _delay_us(40); lcd_write_nibble(0x20);
    lcd_command(0x28); lcd_command(0x0C); lcd_command(LCD_CLEAR_DISPLAY); lcd_command(0x06);
}

void lcd_set_cursor(uint8_t col, uint8_t row) {
    uint8_t row_offsets[] = {0x00, 0x40}; lcd_command(LCD_SET_DDRAM_ADDR | (col + row_offsets[row]));
}

void lcd_print(const char* str) { while (*str) lcd_data(*str++); }


// ================= FUNCȚII KEYPAD =================
void init_keypad() { DDRD = 0x0F; PORTD = 0xFF; }
char scan_keypad() {
    for (uint8_t row = 0; row < 4; row++) {
        PORTD = 0xFF; PORTD &= ~(1 << row); _delay_us(10);
        uint8_t port_val = PIND;
        if (!(port_val & (1 << PD4))) return keyMap[row][0]; 
        if (!(port_val & (1 << PD5))) return keyMap[row][1]; 
        if (!(port_val & (1 << PD6))) return keyMap[row][2]; 
        if (!(port_val & (1 << PD7))) return keyMap[row][3]; 
    }
    return 0; 
}


// ================= FUNCȚII BUZZER & ALARMĂ =================
void beep() {
    for (int i = 0; i < 60; i++) { PORTB |= (1 << BUZZER_PIN); _delay_us(300); PORTB &= ~(1 << BUZZER_PIN); _delay_us(300); }
}

void beep_eroare() {
    for (int i = 0; i < 300; i++) { PORTB |= (1 << BUZZER_PIN); _delay_us(800); PORTB &= ~(1 << BUZZER_PIN); _delay_us(800); }
}

void beep_succes() {
    for (int i = 0; i < 150; i++) { PORTB |= (1 << BUZZER_PIN); _delay_us(200); PORTB &= ~(1 << BUZZER_PIN); _delay_us(200); }
    _delay_ms(100);
    for (int i = 0; i < 150; i++) { PORTB |= (1 << BUZZER_PIN); _delay_us(150); PORTB &= ~(1 << BUZZER_PIN); _delay_us(150); }
}

void alarma_spargere() {
    lcd_command(LCD_CLEAR_DISPLAY);
    lcd_set_cursor(0, 0); lcd_print("!!! ALARMA !!!");
    lcd_set_cursor(0, 1); lcd_print("Efractie minora");
    
    // Sirenă (Clipim Roșu și sunăm alternativ)
    for (int j = 0; j < 5; j++) {
        PORTC |= (1 << RED_LED);
        for (int i = 0; i < 200; i++) { PORTB |= (1 << BUZZER_PIN); _delay_us(400); PORTB &= ~(1 << BUZZER_PIN); _delay_us(400); }
        PORTC &= ~(1 << RED_LED);
        for (int i = 0; i < 200; i++) { PORTB |= (1 << BUZZER_PIN); _delay_us(600); PORTB &= ~(1 << BUZZER_PIN); _delay_us(600); }
    }
}


// ================= FUNCȚII INTERFAȚĂ =================
void afiseaza_ecran_blocat() {
    lcd_command(LCD_CLEAR_DISPLAY);
    lcd_set_cursor(0, 0); lcd_print("Seif BLOCAT");
    lcd_set_cursor(0, 1); lcd_print("PIN: ");
}


// ================= FUNCȚIA PRINCIPALĂ (MAIN) =================
int main(void) {
    for (uint8_t i = 0; i < 30; i++) {
        _delay_ms(1000); 
    }
    // 1. Inițializări Hardware
    DDRC |= (1 << RED_LED) | (1 << GREEN_LED);
    DDRB |= (1 << BUZZER_PIN) | (1 << SERVO_PIN);
    
    PORTB &= ~(1 << SERVO_PIN); // Asigurăm starea inițială LOW pentru Servo
    
    init_timer0_servo();
    lcd_init();
    init_keypad();
    adc_init();

    // Activăm întreruperile globale (Necesar pentru mișcarea Servo-ului)
    sei();

    // 2. Starea Inițială a Seifului (Încuiat)
    set_servo_angle(0); 
    PORTC |= (1 << RED_LED); PORTC &= ~(1 << GREEN_LED);

    lcd_command(LCD_CLEAR_DISPLAY);
    lcd_print("Sistem pornire..");
    lcd_set_cursor(0, 1);
    lcd_print("Asteptam comanda vocala...");
    
    for (uint8_t i = 0; i < 15; i++) {
        _delay_ms(1000); // Pauză de 1 secundă repetată de 15 ori
    }

    afiseaza_ecran_blocat();
    
    // --- PROTECȚIE PORNIRE MICROFON ---
    _delay_ms(1000); // Așteptăm o secundă ca tensiunea pe microfon să se stabilizeze la VCC/2
    adc_read();

    char last_key = 0;

    // 3. Bucla Infinită
    while (1) {
        
        // --- VERIFICARE ALARMĂ MICROFON ---
        // Alarma rulează doar dacă seiful este efectiv închis
        if (!seif_deschis) {
            uint16_t sunet = adc_read();
            
            // Dacă tensiunea scade sub ~0.7V sau sare de ~4.1V, a fost un șoc acustic violent
            if (sunet < 150 || sunet > 850) { 
                alarma_spargere();
                
                // Resetăm starea ecranului după ce se termină sirena
                index_parola = 0;
                afiseaza_ecran_blocat();
                PORTC |= (1 << RED_LED);
            }
        }

        // --- SCANARE TASTATURĂ ---
        char key = scan_keypad();
        
        if (key && key != last_key) {
            beep(); // Sunet scurt pentru confirmare tastă
            
            // Tasta '*' închide forțat seiful în orice moment
            if (key == '*') {
                seif_deschis = false;
                index_parola = 0;
                set_servo_angle(0); // Mutăm motorul înapoi la 0 grade
                
                PORTC |= (1 << RED_LED); PORTC &= ~(1 << GREEN_LED); 
                afiseaza_ecran_blocat();
            }
            // Dacă seiful este închis, preluăm cifrele pentru parolă
            else if (!seif_deschis) {
                parola_introdusa[index_parola] = key;
                index_parola++;
                lcd_data('*'); // Afișăm o steluță ascunsă pe LCD
                
                // La 4 caractere, facem verificarea cu parola secretă
                if (index_parola == 4) {
                    parola_introdusa[4] = '\0'; // Terminăm stringul corect
                    
                    if (strcmp(parola_introdusa, PAROLA_CORECTA) == 0) {
                        // PAROLĂ CORECTĂ
                        beep_succes();
                        seif_deschis = true;
                        set_servo_angle(120); // Rotim motorul la 120 grade ca să deschidem ușa
                        
                        PORTC &= ~(1 << RED_LED); PORTC |= (1 << GREEN_LED); 
                        
                        lcd_command(LCD_CLEAR_DISPLAY);
                        lcd_set_cursor(0, 0); lcd_print("PAROLA CORECTA");
                        lcd_set_cursor(0, 1); lcd_print("Seif Deschis (*)");
                    } else {
                        // PAROLĂ GREȘITĂ
                        beep_eroare();
                        PORTC &= ~(1 << RED_LED); _delay_ms(150); PORTC |= (1 << RED_LED); 
                        
                        lcd_command(LCD_CLEAR_DISPLAY);
                        lcd_set_cursor(0, 0); lcd_print("PAROLA GRESITA!");
                        _delay_ms(1500);
                        
                        afiseaza_ecran_blocat();
                    }
                    index_parola = 0; // Resetăm bufferul de caractere
                }
            }
        }
        
        last_key = key; 
        _delay_ms(50); // Filtru software pentru debouncing butoane
    }
    
    return 0;
}