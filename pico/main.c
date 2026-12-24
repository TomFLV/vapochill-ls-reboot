/* chillbridge: serial port <-> VapoChill ChillControl on a Raspberry Pi Pico.
 * UART0 on GP0 (TX) and GP1 (RX), 9600 8N1, through a MAX3232.
 * LED: on = controller working, slow blink = waiting for it, fast = problem. */
#include "pico/stdlib.h"
#include "hardware/irq.h"
#include "hardware/uart.h"
#include "hardware/watchdog.h"
#include "tusb.h"
#include "../core/chill.h"
#include "usb_chill.h"

#define BAUD 9600
static chill c;
static volatile uint8_t rx[256];                /* USB start-up can block for a */
static volatile uint8_t rx_in;                  /* while, so receive by interrupt */
static uint8_t rx_out;
static char tx[2048];
static unsigned tx_in, tx_out;

static u32 now_ms(void) { return to_ms_since_boot(get_absolute_time()); }

static void on_rx(void)
{
    while (uart_is_readable(uart0)) {
        uint8_t ch = (uint8_t)uart_getc(uart0);
        if ((uint8_t)(rx_in + 1) != rx_out) { rx[rx_in] = ch; rx_in++; }
    }
}

static void print(void *ctx, const char *s)     /* drops output if the PC floods us */
{
    (void)ctx;
    for (; *s && (tx_in + 1) % sizeof tx != tx_out; s++) {
        tx[tx_in] = *s; tx_in = (tx_in + 1) % sizeof tx;
    }
}

void usb_chill_connected(uint16_t bcd)           { chill_connect(&c, bcd, now_ms()); }
void usb_chill_disconnected(void)                { chill_disconnect(&c); }
void usb_chill_sent(void)                        { chill_sent(&c, now_ms()); }
void usb_chill_received(const uint8_t *rec)      { chill_record(&c, rec, now_ms()); }

int main(void)
{
    static u8 out[CHILL_OUT];
    bool pending = false;

    chill_init(&c);
    uart_init(uart0, BAUD);
    gpio_set_function(0, GPIO_FUNC_UART);
    gpio_set_function(1, GPIO_FUNC_UART);
    gpio_pull_up(1);                            /* quiet when nothing is wired */
    irq_set_exclusive_handler(UART0_IRQ, on_rx);
    irq_set_enabled(UART0_IRQ, true);
    uart_set_irq_enables(uart0, true, false);
#ifdef PICO_DEFAULT_LED_PIN
    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
#endif
    tuh_init(0);
    watchdog_enable(8000, true);

    for (;;) {
        u32 now;
        watchdog_update();
        tuh_task();
        usb_chill_poll();
        while (rx_out != rx_in) chill_char(&c, (char)rx[rx_out++], now_ms(), print, NULL);
        if (!c.connected) pending = false;
        if (!pending) pending = chill_poll(&c, now_ms(), out);
        if (pending && usb_chill_send(out)) pending = false;
        while (tx_out != tx_in && uart_is_writable(uart0)) {
            uart_putc_raw(uart0, tx[tx_out]); tx_out = (tx_out + 1) % sizeof tx;
        }
#ifdef PICO_DEFAULT_LED_PIN
        now = now_ms();
        gpio_put(PICO_DEFAULT_LED_PIN, !c.connected ? (now >> 9) & 1
            : !c.seeded || now - c.last_rx > 3000 ? (now >> 6) & 1 : 1);
#else
        (void)now;
#endif
    }
}
