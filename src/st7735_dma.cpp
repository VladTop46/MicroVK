#include "st7735_dma.hpp"
#include <cstring>
#include "simd.hpp"
namespace {
constexpr int CS = 10, DC = 9, RST = 8, TFT_MOSI = 11, TFT_SCK = 12;
constexpr spi_host_device_t HOST = SPI2_HOST;
}
void ST7735DMA::small(const uint8_t *p, size_t n, bool dc) {
    digitalWrite(DC, dc ? HIGH : LOW);
    while (n) {
        size_t k = n > 4 ? 4 : n;
        spi_transaction_t t{};
        t.flags = SPI_TRANS_USE_TXDATA;
        t.length = k * 8;
        memcpy(t.tx_data, p, k);
        ESP_ERROR_CHECK(spi_device_polling_transmit(dev, &t));
        p += k;
        n -= k;
    }
}
void ST7735DMA::command(uint8_t c, const uint8_t *data, size_t n) {
    digitalWrite(CS, LOW);
    small(&c, 1, false);
    if (n)
        small(data, n, true);
    digitalWrite(CS, HIGH);
}
void ST7735DMA::wait() {
    uint32_t start = micros();
    while (pending) {
        spi_transaction_t *done = nullptr;
        ESP_ERROR_CHECK(spi_device_get_trans_result(dev, &done, portMAX_DELAY));
        --pending;
    }
    digitalWrite(CS, HIGH);
    waitUs = micros() - start;
}
void ST7735DMA::setClock(int mhz) {
    if (dev)
        wait();
    if (dev) {
        ESP_ERROR_CHECK(spi_bus_remove_device(dev));
        dev = nullptr;
    }
    spi_device_interface_config_t cfg{};
    cfg.clock_speed_hz = mhz * 1000000;
    cfg.mode = 0;
    cfg.spics_io_num = -1;
    cfg.queue_size = CHUNKS;
    cfg.flags = SPI_DEVICE_HALFDUPLEX;
    ESP_ERROR_CHECK(spi_bus_add_device(HOST, &cfg, &dev));
}
void ST7735DMA::begin(int mhz) {
    pinMode(CS, OUTPUT);
    digitalWrite(CS, HIGH);
    pinMode(DC, OUTPUT);
    pinMode(RST, OUTPUT);
    digitalWrite(DC, HIGH);
    digitalWrite(RST, HIGH);
    delay(10);
    digitalWrite(RST, LOW);
    delay(20);
    digitalWrite(RST, HIGH);
    delay(120);
    spi_bus_config_t bus{};
    bus.mosi_io_num = TFT_MOSI;
    bus.miso_io_num = -1;
    bus.sclk_io_num = TFT_SCK;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = CHUNK_PIXELS * 2;
    ESP_ERROR_CHECK(spi_bus_initialize(HOST, &bus, SPI_DMA_CH_AUTO));
    void *wireAllocation = heap_caps_malloc(N * 2 + 15, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    wire = wireAllocation
               ? reinterpret_cast<uint16_t *>((uintptr_t(wireAllocation) + 15) & ~uintptr_t(15))
               : nullptr;
    if (!wire) {
        Serial.println("DMA SRAM allocation failed");
        abort();
    }
    setClock(10);
    command(0x01);
    delay(150); // reset
    command(0x11);
    delay(150); // sleep out
    const uint8_t rate[] = {0x01, 0x2c, 0x2d};
    command(0xb1, rate, 3);
    command(0xb2, rate, 3);
    const uint8_t partial[] = {0x01, 0x2c, 0x2d, 0x01, 0x2c, 0x2d};
    command(0xb3, partial, 6);
    const uint8_t inv[] = {0x07};
    command(0xb4, inv, 1);
    const uint8_t p1[] = {0xa2, 0x02, 0x84}, p2[] = {0xc5}, p3[] = {0x0a, 0x00},
                  p4[] = {0x8a, 0x2a}, p5[] = {0x8a, 0xee}, vm[] = {0x0e};
    command(0xc0, p1, 3);
    command(0xc1, p2, 1);
    command(0xc2, p3, 2);
    command(0xc3, p4, 2);
    command(0xc4, p5, 2);
    command(0xc5, vm, 1);
    command(0x20);                                // inversion off
    const uint8_t format = 0x05, rotation = 0xa0; // 16-bit, MY|MV, RGB
    command(0x3a, &format, 1);
    command(0x36, &rotation, 1);
    command(0x13);
    delay(10);
    command(0x29);
    delay(100);
    setClock(mhz);
}
void ST7735DMA::window() {
    const uint8_t x[] = {0, 0, 0, W - 1}, y[] = {0, 0, 0, H - 1};
    command(0x2a, x, 4);
    command(0x2b, y, 4);
    command(0x2c);
}
void ST7735DMA::submit(const uint16_t *rgb565) {
    wait(); // DMA must be finished before touching staging buffer or DC
    uint32_t start = micros();
    mvk::swap565(wire, rgb565, N);
    copyUs = micros() - start;
    start = micros();
    window();
    digitalWrite(DC, HIGH);
    digitalWrite(CS, LOW);
    for (int i = 0; i < CHUNKS; ++i) {
        frame[i] = {};
        frame[i].length = CHUNK_PIXELS * 16;
        frame[i].tx_buffer = wire + i * CHUNK_PIXELS;
        esp_err_t err = spi_device_queue_trans(dev, &frame[i], portMAX_DELAY);
        if (err != ESP_OK) {
            wait();
            Serial.printf("DMA queue error: %s (%d)\n", esp_err_to_name(err), int(err));
            delay(100);
            break;
        }
        ++pending;
    }
    queueUs = micros() - start;
}
