#pragma once
#include <Arduino.h>
#include <driver/spi_master.h>
#include <esp_heap_caps.h>

// Standalone ST7735 RGB565 transport. Only this class owns SPI2_HOST.
class ST7735DMA {
  public:
    static constexpr int W = 160, H = 128, N = W * H;
    void begin(int mhz);
    void setClock(int mhz);
    void submit(const uint16_t *rgb565);
    void wait();
    uint32_t copyUs = 0, queueUs = 0, waitUs = 0;

  private:
    spi_device_handle_t dev = nullptr;
    static constexpr int CHUNK_PIXELS = 4096;
    static constexpr int CHUNKS = N / CHUNK_PIXELS;
    static_assert(N % CHUNK_PIXELS == 0, "Whole chunks required");
    spi_transaction_t frame[CHUNKS]{};
    uint16_t *wire = nullptr;
    unsigned pending = 0;
    void command(uint8_t c, const uint8_t *data = nullptr, size_t n = 0);
    void small(const uint8_t *p, size_t n, bool dc);
    void window();
};
