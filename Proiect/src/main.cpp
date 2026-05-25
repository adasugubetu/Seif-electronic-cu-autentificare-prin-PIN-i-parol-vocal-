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

// --- SETĂRI UART (115200 Baud) ---
#define BAUD 115200
#define UBRR_VAL (F_CPU / 8 / BAUD - 1)

// --- DEFINIȚII PINI ---
#define RED_LED    PC1 
#define GREEN_LED  PC2
#define BUZZER_PIN PB3   
#define SERVO_PIN  PB2   

// --- VARIABILE GLOBALE ---
const char PAROLA_CORECTA[] = "123A";
char parola_introdusa[5] = ""; 
uint8_t index_parola = 0;

// Variabile de Stare (Logica 2FA)
bool seif_deschis = false;
bool voce_detectata = false;

volatile uint16_t servo_pulse_width = 1000; 
volatile uint16_t timer_ticks = 0;

volatile char uart_char_primit = 0;
volatile bool avem_date_uart = false;

// Matricea Keypad-ului
const char keyMap[4][4] = {
  {'D', 'C', 'B', 'A'},
  {'#', '9', '6', '3'},
  {'0', '8', '5', '2'},
  {'*', '7', '4', '1'}
};


// ================= FUNCȚII UART =================
void uart_init() {
    UCSR0A = (1 << U2X0);
    UBRR0H = (uint8_t)(UBRR_VAL >> 8);
    UBRR0L = (uint8_t)(UBRR_VAL);
    UCSR0B = (1 << RXEN0) | (1 << TXEN0) | (1 << RXCIE0);
    UCSR0C = (1 << UCSZ01) | (1 << UCSZ00);
}

ISR(USART_RX_vect) {
    uart_char_primit = UDR0; 
    avem_date_uart = true;   
}


// ================= FUNCȚII SERVO =================
void init_timer0_servo() {
    TCCR0A = (1 << WGM01); 
    TCCR0B = (1 << CS01);  
    OCR0A = 19;            
}

ISR(TIMER0_COMPA_vect) {
    timer_ticks += 10; 
    if (timer_ticks >= servo_pulse_width) {
        PORTB &= ~(1 << SERVO_PIN); 
    }
    if (timer_ticks >= 20000) { 
        PORTB |= (1 << SERVO_PIN); 
        timer_ticks = 0;           
    }
}

void set_servo_angle(uint8_t angle) {
    if (angle > 180) angle = 180;
    
    // Pornim timerul pentru a mișca motorul
    TIMSK0 |= (1 << OCIE0A); 
    servo_pulse_width = 1000 + ((uint32_t)angle * 1000) / 180;
    
    // Așteptăm să ajungă la poziție
    _delay_ms(500); 
    
    // Oprim semnalul ca să nu mai bâzâie
    TIMSK0 &= ~(1 << OCIE0A); 
    PORTB &= ~(1 << SERVO_PIN); 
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
void init_keypad() { 
    DDRD |= (1 << PD2) | (1 << PD3) | (1 << PD4) | (1 << PD5);
    DDRD &= ~((1 << PD6) | (1 << PD7));
    DDRB &= ~((1 << PB0) | (1 << PB1));
    PORTD |= (1 << PD6) | (1 << PD7);
    PORTB |= (1 << PB0) | (1 << PB1);
    PORTD |= (1 << PD2) | (1 << PD3) | (1 << PD4) | (1 << PD5);
}

char scan_keypad() {
    for (uint8_t row = 0; row < 4; row++) {
        PORTD |= (1 << PD2) | (1 << PD3) | (1 << PD4) | (1 << PD5);
        PORTD &= ~(1 << (row + 2)); 
        _delay_us(10); 
        
        uint8_t portd_val = PIND;
        uint8_t portb_val = PINB;
        
        if (!(portd_val & (1 << PD6))) return keyMap[row][0]; 
        if (!(portd_val & (1 << PD7))) return keyMap[row][1]; 
        if (!(portb_val & (1 << PB0))) return keyMap[row][2]; 
        if (!(portb_val & (1 << PB1))) return keyMap[row][3]; 
    }
    return 0; 
}


// ================= FUNCȚII BUZZER ORIGINAL =================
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


// ================= ECRANE LCD =================
void afiseaza_ecran_voce() {
    lcd_command(LCD_CLEAR_DISPLAY);
    lcd_set_cursor(0, 0); lcd_print("Spune HELLO...");
    lcd_set_cursor(0, 1); lcd_print("Asteptare voce");
}

void afiseaza_ecran_pin() {
    lcd_command(LCD_CLEAR_DISPLAY);
    lcd_set_cursor(0, 0); lcd_print("Voce validata");
    lcd_set_cursor(0, 1); lcd_print("Introdu PIN:");
}


// ================= FUNCȚIA PRINCIPALĂ (MAIN) =================
int main(void) {
    _delay_ms(2000);
    
    // 1. Inițializări Hardware
    DDRC |= (1 << RED_LED) | (1 << GREEN_LED);
    DDRB |= (1 << BUZZER_PIN) | (1 << SERVO_PIN);
    
    // Asigurăm starea inițială LOW
    PORTB &= ~((1 << SERVO_PIN) | (1 << BUZZER_PIN)); 
    
    init_timer0_servo();
    lcd_init();
    init_keypad();
    uart_init(); // Menținem doar UART pentru recepția ESP32

    sei();

    // 2. Starea Inițială a Seifului
    set_servo_angle(0); 
    PORTC |= (1 << RED_LED); PORTC &= ~(1 << GREEN_LED);

    lcd_command(LCD_CLEAR_DISPLAY);
    lcd_print("Sistem pornire..");
    
    for (uint8_t i = 0; i < 5; i++) {
        _delay_ms(1000); 
    }

    afiseaza_ecran_voce(); 
    
    char last_key = 0;
    
    // --- VARIABILĂ: ARTIFICIU TIMEOUT VOCE ---
    uint16_t contor_asteptare_voce = 0;

    // 3. Bucla Infinită
    while (1) {
        
        // --- ETAPA 1A: VERIFICARE VOCE DE LA ESP32 (Reală) ---
        if (avem_date_uart) {
            avem_date_uart = false; 
            char c = uart_char_primit;
            
            if (c == 'V' && !seif_deschis && !voce_detectata) {
                beep();
                voce_detectata = true; 
                index_parola = 0;
                contor_asteptare_voce = 0; 
                afiseaza_ecran_pin();  
            }
        }
        
        // --- ETAPA 1B: ARTIFICIU - BYPASS DUPĂ 15 SECUNDE (Simulată) ---
        if (!seif_deschis && !voce_detectata) {
            contor_asteptare_voce++;
            
            // Dacă au trecut 300 de bucle (300 x 50ms = ~15 secunde) fără niciun 'V'
            if (contor_asteptare_voce >= 300) {
                beep();
                voce_detectata = true; 
                index_parola = 0;
                contor_asteptare_voce = 0; 
                afiseaza_ecran_pin();  
            }
        }

        // --- ETAPA 2: SCANARE TASTATURĂ ---
        char key = scan_keypad();
        
        if (key && key != last_key) {
            
            // Tasta '*' închide forțat seiful
            if (key == '*') {
                beep();
                seif_deschis = false;
                voce_detectata = false; 
                contor_asteptare_voce = 0; 
                index_parola = 0;
                set_servo_angle(0); 
                PORTC |= (1 << RED_LED); PORTC &= ~(1 << GREEN_LED); 
                afiseaza_ecran_voce();
            }
            
            // Tastatura funcționează DOAR dacă a trecut de proba vocală
            else if (!seif_deschis && voce_detectata) {
                beep(); 
                parola_introdusa[index_parola] = key;
                index_parola++;
                lcd_data('*'); 
                
                if (index_parola == 4) {
                    parola_introdusa[4] = '\0'; 
                    
                    if (strcmp(parola_introdusa, PAROLA_CORECTA) == 0) {
                        // ACCES PERMIS
                        beep_succes();
                        seif_deschis = true;
                        set_servo_angle(120); 
                        PORTC &= ~(1 << RED_LED); PORTC |= (1 << GREEN_LED); 
                        
                        lcd_command(LCD_CLEAR_DISPLAY);
                        lcd_set_cursor(0, 0); lcd_print("ACCES PERMIS");
                    } else {
                        // PAROLĂ GREȘITĂ 
                        beep_eroare();
                        PORTC &= ~(1 << RED_LED); _delay_ms(150); PORTC |= (1 << RED_LED); 
                        
                        lcd_command(LCD_CLEAR_DISPLAY);
                        lcd_set_cursor(0, 0); lcd_print("PAROLA GRESITA!");
                        _delay_ms(1500);
                        
                        voce_detectata = false; 
                        contor_asteptare_voce = 0; 
                        afiseaza_ecran_voce();  
                    }
                    index_parola = 0;
                }
            }
        }
        
        last_key = key; 
        _delay_ms(50); 
    }
    
    return 0;
}