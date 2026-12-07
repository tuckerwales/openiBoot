#include "openiboot.h"
#include "arm/arm.h"
#include "spi.h"
#include "hardware/spi.h"
#include "util.h"
#include "clock.h"
#include "chipid.h"
#include "timer.h"
#include "interrupt.h"

static const SPIRegister SPIRegs[NUM_SPIPORTS] = {
	{SPI0 + CONTROL, SPI0 + SETUP, SPI0 + STATUS, SPI0 + PIN, SPI0 + TXDATA, SPI0 + RXDATA, SPI0 + CLKDIVIDER, SPI0 + SPCNT, SPI0 + SPIDD},
	{SPI1 + CONTROL, SPI1 + SETUP, SPI1 + STATUS, SPI1 + PIN, SPI1 + TXDATA, SPI1 + RXDATA, SPI1 + CLKDIVIDER, SPI1 + SPCNT, SPI1 + SPIDD},
	{SPI2 + CONTROL, SPI2 + SETUP, SPI2 + STATUS, SPI2 + PIN, SPI2 + TXDATA, SPI2 + RXDATA, SPI2 + CLKDIVIDER, SPI2 + SPCNT, SPI2 + SPIDD}
};

static SPIInfo spi_info[NUM_SPIPORTS];

int spi_setup() {
	clock_gate_switch(SPI0_CLOCKGATE, ON);
	clock_gate_switch(SPI1_CLOCKGATE, ON);
	clock_gate_switch(SPI2_CLOCKGATE, ON);

	memset(spi_info, 0, sizeof(SPIInfo) * NUM_SPIPORTS);

	int i;
	for(i = 0; i < NUM_SPIPORTS; i++) {
		spi_info[i].clockSource = NCLK;
		SET_REG(SPIRegs[i].control, 0);
	}

	// No interrupt setup: transfers are polled (see spi_tx/spi_rx/spi_txrx)

	return 0;
}

static void spi_txdata(int port, const volatile void *buff, int from, int to)
{
	int i=from>>spi_info[port].wordSize;
	int j=to>>spi_info[port].wordSize;
	switch(spi_info[port].wordSize)
	{
		case 0: // 8-bytes
			{
				uint8_t *buf = (uint8_t*)buff;
				for(;i<j;i++)
				{
					SET_REG(SPIRegs[port].txData, buf[i]);
				}
			}
			break;

		case 1: // 16-bytes
			{
				uint16_t *buf = (uint16_t*)buff;
				for(;i<j;i++)
				{
					SET_REG(SPIRegs[port].txData, buf[i]);
				}
			}
			break;

		case 2: // 32-bytes
			{
				uint32_t *buf = (uint32_t*)buff;
				for(;i<j;i++)
				{
					SET_REG(SPIRegs[port].txData, buf[i]);
				}
			}
			break;
	}
}

static void spi_rxdata(int port, const volatile void *buff, int from, int to)
{
	int i=from>>spi_info[port].wordSize;
	int j=to>>spi_info[port].wordSize;
	switch(spi_info[port].wordSize)
	{
		case 0: // 8-bytes
			{
				uint8_t *buf = (uint8_t*)buff;
				for(;i<j;i++)
				{
					buf[i] = GET_REG(SPIRegs[port].rxData);
				}
			}
			break;

		case 1: // 16-bytes
			{
				uint16_t *buf = (uint16_t*)buff;
				for(;i<j;i++)
				{
					buf[i] = GET_REG(SPIRegs[port].rxData);
				}
			}
			break;

		case 2: // 32-bytes
			{
				uint32_t *buf = (uint32_t*)buff;
				for(;i<j;i++)
				{
					buf[i] = GET_REG(SPIRegs[port].rxData);
				}
			}
			break;
	}
}

// Transfers are polled: there is no SPI interrupt handler, so every transfer
// blocks until it finishes. Each wait gives up if the controller makes no
// progress for this long, so a missing or wedged device returns an error
// instead of hanging the boot.
#define SPI_TX_IDLE_TIMEOUT_US	100000
#define SPI_RX_IDLE_TIMEOUT_US	1000

#define SPI_STATUS_TX_READY	(1 << 1)
#define SPI_TX_FIFO_LEVEL(status)	GET_BITS((status), 4, 4)
#define SPI_RX_FIFO_LEVEL(status)	GET_BITS((status), 8, 4)

static void spi_ack_status(int port) {
	SET_REG(SPIRegs[port].status, GET_REG(SPIRegs[port].status));
}

static int spi_timed_out(int port, const char* what) {
	DebugPrintf("spi%d: %s timed out\r\n", port, what);
	spi_ack_status(port);
	return -1;
}

static int spi_nonblocking_unsupported(int port) {
	bufferPrintf("spi%d: non-blocking transfers are not supported\r\n", port);
	return -1;
}

// Wait for everything queued in the TX FIFO to be clocked out.
static int spi_wait_tx_drained(int port) {
	uint64_t startTime = timer_get_system_microtime();
	while(SPI_TX_FIFO_LEVEL(GET_REG(SPIRegs[port].status)) != 0) {
		if(has_elapsed(startTime, SPI_TX_IDLE_TIMEOUT_US))
			return -1;
	}
	return 0;
}

// Top up the TX FIFO from buffer. Returns how many bytes were queued.
static int spi_fill_tx(int port, uint32_t status, const uint8_t* buffer, int current, int len) {
	int toTX = len - current;
	int canTX = (MAX_TX_BUFFER - SPI_TX_FIFO_LEVEL(status)) << spi_info[port].wordSize;
	if(toTX > canTX)
		toTX = canTX;
	if(toTX > 0)
		spi_txdata(port, buffer, current, current + toTX);
	return toTX > 0 ? toTX : 0;
}

// Drain the RX FIFO into buffer. Returns how many bytes were read.
static int spi_drain_rx(int port, uint32_t status, uint8_t* buffer, int current, int len) {
	int toRX = len - current;
	int canRX = SPI_RX_FIFO_LEVEL(status) << spi_info[port].wordSize;
	if(toRX > canRX)
		toRX = canRX;
	if(toRX > 0)
		spi_rxdata(port, buffer, current, current + toRX);
	return toRX > 0 ? toRX : 0;
}

int spi_tx(int port, const uint8_t* buffer, int len, int block, int unknown) {
	if(port > (NUM_SPIPORTS - 1)) {
		return -1;
	}

	if(!block) {
		return spi_nonblocking_unsupported(port);
	}

	SET_REG(SPIRegs[port].control, GET_REG(SPIRegs[port].control) | (1 << 2));
	SET_REG(SPIRegs[port].control, GET_REG(SPIRegs[port].control) | (1 << 3));

	int txCurrentLen = (len > MAX_TX_BUFFER) ? MAX_TX_BUFFER : len;

	if(unknown == 0) {
		SET_REG(SPIRegs[port].cnt, 0);
	}

	spi_txdata(port, buffer, 0, txCurrentLen);

	SET_REG(SPIRegs[port].control, 1);

	// Feed the rest of the data as the FIFO drains
	uint64_t lastProgress = timer_get_system_microtime();
	while(txCurrentLen < len) {
		uint32_t status = GET_REG(SPIRegs[port].status);
		if(status & SPI_STATUS_TX_READY) {
			int queued = spi_fill_tx(port, status, buffer, txCurrentLen, len);
			if(queued > 0) {
				txCurrentLen += queued;
				lastProgress = timer_get_system_microtime();
			}
			SET_REG(SPIRegs[port].status, status);
		}

		if(has_elapsed(lastProgress, SPI_TX_IDLE_TIMEOUT_US)) {
			return spi_timed_out(port, "tx");
		}
	}

	if(spi_wait_tx_drained(port) != 0) {
		return spi_timed_out(port, "tx drain");
	}

	spi_ack_status(port);
	return len;
}

int spi_rx(int port, uint8_t* buffer, int len, int block, int noTransmitJunk) {
	if(port > (NUM_SPIPORTS - 1)) {
		return -1;
	}

	if(!block) {
		return spi_nonblocking_unsupported(port);
	}

	SET_REG(SPIRegs[port].control, GET_REG(SPIRegs[port].control) | (1 << 2));
	SET_REG(SPIRegs[port].control, GET_REG(SPIRegs[port].control) | (1 << 3));

	if(noTransmitJunk == 0) {
		SET_REG(SPIRegs[port].setup, GET_REG(SPIRegs[port].setup) | 1);
	}

	SET_REG(SPIRegs[port].cnt, (len + ((1<<spi_info[port].wordSize)-1)) >> spi_info[port].wordSize);
	SET_REG(SPIRegs[port].control, 1);

	// Read data as it arrives in the FIFO
	int ret = len;
	int rxCurrentLen = 0;
	uint64_t lastProgress = timer_get_system_microtime();
	while(rxCurrentLen < len) {
		uint32_t status = GET_REG(SPIRegs[port].status);
		int received = spi_drain_rx(port, status, buffer, rxCurrentLen, len);
		if(received > 0) {
			rxCurrentLen += received;
			lastProgress = timer_get_system_microtime();
			SET_REG(SPIRegs[port].status, status);
		}

		if(has_elapsed(lastProgress, SPI_RX_IDLE_TIMEOUT_US)) {
			ret = spi_timed_out(port, "rx");
			break;
		}
	}

	if(noTransmitJunk == 0) {
		SET_REG(SPIRegs[port].setup, GET_REG(SPIRegs[port].setup) & ~1);
	}

	spi_ack_status(port);
	return ret;
}

int spi_txrx(int port, const uint8_t* outBuffer, int outLen, uint8_t* inBuffer, int inLen, int block)
{
	if(port > (NUM_SPIPORTS - 1)) {
		return -1;
	}

	if(!block) {
		return spi_nonblocking_unsupported(port);
	}

	SET_REG(SPIRegs[port].control, GET_REG(SPIRegs[port].control) | (1 << 2));
	SET_REG(SPIRegs[port].control, GET_REG(SPIRegs[port].control) | (1 << 3));

	int txCurrentLen = (outLen > MAX_TX_BUFFER) ? MAX_TX_BUFFER : outLen;

	spi_txdata(port, outBuffer, 0, txCurrentLen);

	SET_REG(SPIRegs[port].cnt, (inLen + ((1<<spi_info[port].wordSize)-1)) >> spi_info[port].wordSize);
	SET_REG(SPIRegs[port].control, 1);

	// Feed TX and drain RX until both are complete
	int rxCurrentLen = 0;
	uint64_t lastProgress = timer_get_system_microtime();
	while(txCurrentLen < outLen || rxCurrentLen < inLen) {
		uint32_t status = GET_REG(SPIRegs[port].status);
		int progress = 0;

		if(txCurrentLen < outLen && (status & SPI_STATUS_TX_READY)) {
			int queued = spi_fill_tx(port, status, outBuffer, txCurrentLen, outLen);
			txCurrentLen += queued;
			progress += queued;
		}

		if(rxCurrentLen < inLen) {
			int received = spi_drain_rx(port, status, inBuffer, rxCurrentLen, inLen);
			rxCurrentLen += received;
			progress += received;
		}

		SET_REG(SPIRegs[port].status, status);

		if(progress > 0) {
			lastProgress = timer_get_system_microtime();
		} else if(has_elapsed(lastProgress, SPI_TX_IDLE_TIMEOUT_US)) {
			return spi_timed_out(port, "txrx");
		}
	}

	if(spi_wait_tx_drained(port) != 0) {
		return spi_timed_out(port, "txrx drain");
	}

	spi_ack_status(port);
	return inLen;
}

void spi_set_baud(int port, int baud, SPIWordSize wordSize, int isMaster, int isActiveLow, int lastClockEdgeMissing) {
	if(port > (NUM_SPIPORTS - 1)) {
		return;
	}

	SET_REG(SPIRegs[port].control, 0);

	switch(wordSize) {
		case SPIWordSize8:
			spi_info[port].wordSize = 0;
			break;

		case SPIWordSize16:
			spi_info[port].wordSize = 1;
			break;

		case SPIWordSize32:
			spi_info[port].wordSize = 2;
			break;
	}

	spi_info[port].isActiveLow = isActiveLow;
	spi_info[port].lastClockEdgeMissing = lastClockEdgeMissing;

	uint32_t clockFrequency;

	if(spi_info[port].clockSource == PCLK) {
		clockFrequency = clock_get_frequency(FrequencyBasePeripheral);
	} else {
		clockFrequency = clock_get_frequency(FrequencyBaseFixed);
	}

	uint32_t divider;

	if(chipid_spi_clocktype() != 0) {
		divider = clockFrequency / baud;
		if(divider < 2)
			divider = 2;
	} else {
		divider = clockFrequency / (baud * 2 - 1);
	}

	if(divider > MAX_DIVIDER) {
		return;
	}

	SET_REG(SPIRegs[port].clkDivider, divider);
	spi_info[port].baud = baud;
	spi_info[port].isMaster = isMaster;

	uint32_t options = (lastClockEdgeMissing << 1)
			| (isActiveLow << 2)
			| ((isMaster ? 0x3 : 0) << 3)
			| ((spi_info[port].option5 ? 0x2 : 0x3D) << 5)
			| (spi_info[port].clockSource << CLOCK_SHIFT)
			| spi_info[port].wordSize << 13;

	SET_REG(SPIRegs[port].setup, options);
	SET_REG(SPIRegs[port].pin, 0);
	SET_REG(SPIRegs[port].control, 1);

}
