#include "NRF24L01P.h"
#include "spi.h"
#include "cmsis_os.h"
#include <string.h>

#define NRF_CHANNEL       76U
#define NRF_TX_TIMEOUT_MS 20U
#define NRF_RX_EMPTY      0x01U

/* 调试器查看最近一次初始化或发送失败的原因。 */
typedef enum {
    NRF_OK, NRF_SPI_ERROR, NRF_INVALID_STATUS, NRF_REG_MISMATCH,
    NRF_ADDR_MISMATCH, NRF_NO_ACK, NRF_TX_TIMEOUT
} NrfError;
static volatile NrfError nrf_error;

uint8_t NRF24L01_GetError(void)
{
    return (uint8_t)nrf_error;
}

/* 本工程最长的 SPI 操作是 1 字节命令 + 5 字节地址。 */
static bool transfer(uint8_t cmd, const uint8_t *data, uint8_t *result, uint8_t len)
{
    uint8_t tx[1 + NRF_ADDR_WIDTH] = {cmd};
    uint8_t rx[1 + NRF_ADDR_WIDTH];

    if (len > NRF_ADDR_WIDTH) return false;
    if (data != NULL) memcpy(tx + 1, data, len);

    Clr_NRF24L01_CSN;
    HAL_StatusTypeDef status = HAL_SPI_TransmitReceive(&hspi1, tx, rx, len + 1U, 5U);
    Set_NRF24L01_CSN;

    /* STATUS 的 bit7 固定为 0，断线读到 0xFF 不能当成发送成功。 */
    if (status != HAL_OK || (rx[0] & 0x80U)) {
        nrf_error = status != HAL_OK ? NRF_SPI_ERROR : NRF_INVALID_STATUS;
        return false;
    }
    if (result != NULL) memcpy(result, rx + 1, len);
    return true;
}

static bool write_reg(uint8_t reg, uint8_t value)
{
    return transfer(SPI_WRITE_REG | reg, &value, NULL, 1);
}

static bool read_reg(uint8_t reg, uint8_t *value)
{
    return transfer(SPI_READ_REG | reg, NULL, value, 1);
}

static bool configure_reg(uint8_t reg, uint8_t value)
{
    uint8_t actual;
    if (!write_reg(reg, value) || !read_reg(reg, &actual)) return false;
    if (actual == value) return true;
    nrf_error = NRF_REG_MISMATCH;
    return false;
}

static bool set_address(uint8_t reg, const uint8_t *address)
{
    uint8_t check[NRF_ADDR_WIDTH];
    if (!transfer(SPI_WRITE_REG | reg, address, NULL, NRF_ADDR_WIDTH)
        || !transfer(SPI_READ_REG | reg, NULL, check, NRF_ADDR_WIDTH)) return false;
    if (memcmp(check, address, NRF_ADDR_WIDTH) == 0) return true;
    nrf_error = NRF_ADDR_MISMATCH;
    return false;
}

bool NRF24L01_Init(void)
{
    nrf_error = NRF_OK;
    Clr_NRF24L01_CE;
    Set_NRF24L01_CSN;
    /* 头车交棒时已上电数秒，重试时不再重复等待上电复位。 */
    uint32_t uptime = HAL_GetTick();
    if (uptime < 110U) osDelay(110U - uptime);

    /* 只启用管道 0，固定长度，16 位 CRC，1 Mbps，自动应答。 */
    return configure_reg(CONFIG, 0x0C)
        && configure_reg(SETUP_AW, 0x03)
        && configure_reg(EN_AA, 0x01)
        && configure_reg(EN_RXADDR, 0x01)
        && configure_reg(RX_PW_P0, RX_PLOAD_WIDTH)
        && configure_reg(SETUP_RETR, 0x1A)  // 间隔 500 us，最多重发 10 次
        && configure_reg(RF_CH, NRF_CHANNEL)
        && write_reg(RF_SETUP, 0x06)
        && write_reg(STATUS, RX_OK | TX_OK | MAX_TX)
        && transfer(FLUSH_RX, NULL, NULL, 0)
        && transfer(FLUSH_TX, NULL, NULL, 0);
}

bool RX_Mode(const uint8_t address[NRF_ADDR_WIDTH])
{
    Clr_NRF24L01_CE;
    if (!set_address(RX_ADDR_P0, address) || !configure_reg(CONFIG, 0x0F)) return false;
    osDelay(6);  // 等待晶振稳定后再拉高 CE
    Set_NRF24L01_CE;
    return true;
}

bool TX_Mode(const uint8_t address[NRF_ADDR_WIDTH])
{
    Clr_NRF24L01_CE;
    /* 自动应答要求发送地址和接收 ACK 的管道 0 地址一致。 */
    if (!set_address(TX_ADDR, address) || !set_address(RX_ADDR_P0, address)
        || !configure_reg(CONFIG, 0x0E)) return false;
    osDelay(6);
    return true;
}

bool NRF24L01_TxPacket(uint8_t value)
{
    nrf_error = NRF_OK;
    /* 上次达到重发上限或超时后，FIFO 中可能还有未发出的旧包。 */
    if (!transfer(FLUSH_TX, NULL, NULL, 0)
        || !write_reg(STATUS, TX_OK | MAX_TX)
        || !transfer(WR_TX_PLOAD, &value, NULL, 1)) return false;

    Set_NRF24L01_CE;
    uint32_t start = HAL_GetTick();
    osDelay(2);  // 1 kHz 系统节拍，保证 CE 高电平超过 10 us
    Clr_NRF24L01_CE;

    /* 轮询状态寄存器，不依赖 IRQ 接线，等待期间让出 CPU 给底盘。 */
    do {
        uint8_t status;
        if (!read_reg(STATUS, &status)) return false;
        if (status & MAX_TX) {
            nrf_error = NRF_NO_ACK;
            return false;
        }
        if (status & TX_OK) return true;
        osDelay(1);
    } while (HAL_GetTick() - start < NRF_TX_TIMEOUT_MS);
    nrf_error = NRF_TX_TIMEOUT;
    return false;
}

bool NRF24L01_RxPacket(uint8_t *value)
{
    /* 查 FIFO 而非只看 RX_DR，避免清中断时漏掉紧接着到达的包。 */
    uint8_t fifo;
    if (!read_reg(FIFO_STATUS, &fifo) || (fifo & NRF_RX_EMPTY)) return false;
    if (!transfer(RD_RX_PLOAD, NULL, value, RX_PLOAD_WIDTH)) return false;
    write_reg(STATUS, RX_OK);
    return true;
}
