/*
  Arduino Nano (ATmega328P @ 16MHz) + WS2812/NeoPixel 8x8 matrix
  Data: D6 (PD6)

  - No Adafruit_NeoPixel / No FastLED
  - Bare-metal-ish timing using direct PORT writes + inline asm
  - GRB color order
*/

#include <avr/io.h>
#include <avr/interrupt.h>
#include <util/delay.h>
#include <stdint.h>

#define WIDTH  8
#define HEIGHT 8
#define NUMLEDS (WIDTH * HEIGHT)

// D6 = PD6
#define LED_DDR   DDRD
#define LED_PORT  PORTD
#define LED_BIT   6

static uint8_t fb[NUMLEDS * 3]; // GRB framebuffer

static inline void pin_init() {
  LED_DDR  |= (1 << LED_BIT);    // output
  LED_PORT &= ~(1 << LED_BIT);   // low
}

static inline void ws2812_latch() {
  // WS2812 latch requires >50us low
  _delay_us(80);
}

// Serpentine mapping (common 8x8 panels):
// Row 0: left->right, Row 1: right->left, etc.
static inline uint16_t xy_to_index(uint8_t x, uint8_t y) {
  if (y & 1) return (uint16_t)y * WIDTH + (WIDTH - 1 - x);
  return (uint16_t)y * WIDTH + x;
}

static inline void setPixelXY(uint8_t x, uint8_t y, uint8_t r, uint8_t g, uint8_t b) {
  if (x >= WIDTH || y >= HEIGHT) return;
  uint16_t i = xy_to_index(x, y) * 3;
  fb[i + 0] = g;  // GRB
  fb[i + 1] = r;
  fb[i + 2] = b;
}

static inline uint8_t scale8(uint8_t v, uint8_t s) {
  return (uint16_t)v * (uint16_t)s / 255;
}

// Tiny HSV->RGB (good enough for pretty gradients)
static inline void hsv2rgb(uint8_t h, uint8_t s, uint8_t v, uint8_t &r, uint8_t &g, uint8_t &b) {
  if (s == 0) { r = g = b = v; return; }

  uint8_t region = h / 43;          // 0..5
  uint8_t rem    = (h - region*43) * 6;

  uint8_t p = (uint16_t)v * (255 - s) / 255;
  uint8_t q = (uint16_t)v * (255 - ((uint16_t)s * rem / 255)) / 255;
  uint8_t t = (uint16_t)v * (255 - ((uint16_t)s * (255 - rem) / 255)) / 255;

  switch (region) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default:r = v; g = p; b = q; break;
  }
}

// WS2812 send: 800kHz, tuned for 16MHz AVR.
// Interrupts disabled during send (WS2812 timing is picky).
static inline void ws2812_send(uint8_t *data, uint16_t len) {
  uint8_t oldSREG = SREG;
  cli();

  uint8_t *ptr = data;
  uint16_t n = len;

  asm volatile(
    "1:\n\t"                          // byte loop
    "  ld __tmp_reg__, %a[ptr]+\n\t"  // load byte
    "  ldi r18, 8\n\t"                // 8 bits
    "2:\n\t"                          // bit loop
    "  sbi %[port], %[bit]\n\t"       // HIGH

    // baseline high time (~0.35us)
    "  nop\n\t""  nop\n\t""  nop\n\t""  nop\n\t""  nop\n\t"

    // if bit=0, go LOW earlier
    "  sbrs __tmp_reg__, 7\n\t"
    "  cbi %[port], %[bit]\n\t"

    // extra high time for '1'
    "  nop\n\t""  nop\n\t""  nop\n\t""  nop\n\t""  nop\n\t""  nop\n\t""  nop\n\t"

    // ensure LOW
    "  cbi %[port], %[bit]\n\t"

    // low padding to complete ~1.25us bit period
    "  nop\n\t""  nop\n\t""  nop\n\t""  nop\n\t""  nop\n\t""  nop\n\t""  nop\n\t""  nop\n\t"

    "  lsl __tmp_reg__\n\t"           // next bit
    "  dec r18\n\t"
    "  brne 2b\n\t"

    "  sbiw %[n], 1\n\t"
    "  brne 1b\n\t"
    : [ptr] "+e" (ptr), [n] "+w" (n)
    : [port] "I" (_SFR_IO_ADDR(LED_PORT)),
      [bit]  "I" (LED_BIT)
    : "r18"
  );

  SREG = oldSREG;
}

static inline void show() {
  ws2812_send(fb, (uint16_t)(NUMLEDS * 3));
  ws2812_latch();
}

// ---- Animation ----
static uint16_t t = 0;

static inline uint8_t tri8(uint8_t x) {
  // triangle wave 0..255..0
  if (x & 0x80) return 255 - ((x & 0x7F) << 1);
  return (x & 0x7F) << 1;
}

static inline void render() {
  uint8_t breath = tri8((uint8_t)(t >> 1));      // slow-ish breathing brightness
  uint8_t baseV  = 40 + scale8(200, breath);     // keep visible but not retina-melting

  for (uint8_t y = 0; y < HEIGHT; y++) {
    for (uint8_t x = 0; x < WIDTH; x++) {
      uint8_t hue = (uint8_t)(t + x * 14 + y * 9);
      uint8_t r, g, b;
      hsv2rgb(hue, 220, baseV, r, g, b);

      // tiny highlight moving diagonally
      uint8_t k = (uint8_t)(t + x*17 + y*29);
      if (k == 0) { r = 255; g = 255; b = 255; }

      setPixelXY(x, y, r, g, b);
    }
  }
}

void setup() {
  pin_init();
  ws2812_latch();
}

void loop() {
  render();
  show();
  t++;
  _delay_ms(20);
}
