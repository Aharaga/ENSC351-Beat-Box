#include "fader.h"

#include <stdio.h>
#include <stdint.h>             // uint8_t, uint32_t
#include <fcntl.h>              // open, O_RDWR
#include <unistd.h>             // close
#include <sys/ioctl.h>          // ioctl
#include <linux/spi/spidev.h>   // SPI_IOC_*, struct spi_ioc_transfer

#define SPI_DEVICE    "/dev/spidev0.0"
#define SPI_SPEED_HZ  1000000
#define ADC_MAX       4095      // 12-bit ADC: 0 to 4095

// File descriptor for the SPI device. "static" keeps it private to this file.
static int spi_fd = -1;

// Checks each step and if we return 0 all the faders are ready
int fader_init(void)
{
    spi_fd = open(SPI_DEVICE, O_RDWR);
    if (spi_fd < 0) {
        perror("fader failed to open SPI");
        return -1;
    }

    uint8_t mode = SPI_MODE_0;
    if (ioctl(spi_fd, SPI_IOC_WR_MODE, &mode) < 0) {
        perror("fader failed to set SPI mode");
        close(spi_fd);
        spi_fd = -1;
        return -1;
    }

    uint8_t bits = 8;
    if (ioctl(spi_fd, SPI_IOC_WR_BITS_PER_WORD, &bits) < 0) {
        perror("fader: SPI set bits per word failed");
        close(spi_fd);
        spi_fd = -1;
        return -1;
    }

    uint32_t speed = SPI_SPEED_HZ;
    if (ioctl(spi_fd, SPI_IOC_WR_MAX_SPEED_HZ, &speed) < 0) {
        perror("fader: SPI set speed failed");
        close(spi_fd);
        spi_fd = -1;
        return -1;
    }

    return 0;
}

// Reads the raw 12-bit value (0-4095) from a channel, -1 if anything fails
int fader_get_raw(int channel)
{
    // Checks to make sure SPI is open and channel is 0-7
    if (spi_fd < 0 || channel < 0 || channel > 7) {
        return -1;
    }

    // 3 byte MCP3208 Command
    uint8_t tx[3];
    tx[0] = 0x06 | (channel >> 2);
    tx[1] = (channel & 3) << 6;
    tx[2] = 0x00;
    uint8_t rx[3] = {0};

    // Describes the SPI transfer
    struct spi_ioc_transfer transfer = {
        .tx_buf = (unsigned long)tx,
        .rx_buf = (unsigned long)rx,
        .len = 3,
        .speed_hz = SPI_SPEED_HZ,
        .bits_per_word = 8
    };

    // Sends the command and receives the reply at the same time
    if (ioctl(spi_fd, SPI_IOC_MESSAGE(1), &transfer) < 0) {
        perror("fader: SPI transfer failed");
        return -1;
    }

    // Combines the low 4 bits of rx[1] with all 8 bits of rx[2] into a 12-bit value
    return ((rx[1] & 0x0F) << 8) | rx[2];
}

// Converts the raw reading to 0.0 - 1.0, -1.0 if the read failed
float fader_get(int channel)
{
    int raw = fader_get_raw(channel);
    if (raw < 0) {
        return -1.0f;
    }
    return (float)raw / ADC_MAX;
}

// Closes the SPI device if it is open
void fader_close(void)
{
    if (spi_fd >= 0) {
        close(spi_fd);
        spi_fd = -1;
    }
}