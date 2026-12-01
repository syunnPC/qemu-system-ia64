#ifndef HW_PCNET_H
#define HW_PCNET_H

#define PCNET_IOPORT_SIZE       0x20
#define PCNET_PNPMMIO_SIZE      0x20

#define PCNET_LOOPTEST_CRC      1
#define PCNET_LOOPTEST_NOCRC    2

#include "system/memory.h"
#include "hw/core/irq.h"

/* BUS CONFIGURATION REGISTERS */
#define BCR_MSRDA    0
#define BCR_MSWRA    1
#define BCR_MC       2
#define BCR_LNKST    4
#define BCR_LED1     5
#define BCR_LED2     6
#define BCR_LED3     7
#define BCR_FDC      9
#define BCR_BSBC     18
#define BCR_EECAS    19
#define BCR_SWS      20
#define BCR_PLAT     22
/* Am79C971 (PCnet-FAST): MII management port to the external PHY */
#define BCR_MIICAS   32
#define BCR_MIIADDR  33
#define BCR_MIIMDR   34

/* BCR19 */
#define BCR19_PVALID 0x8000
#define BCR19_PREAD  0x4000
#define BCR19_EEDET  0x2000
#define BCR19_EEN    0x0010
#define BCR19_ECS    0x0004
#define BCR19_ESK    0x0002
#define BCR19_EDI    0x0001     /* EDO when read */

#define PCNET_PHY_ADDR      1   /* where the Am79C971 boards put the PHY */
#define PCNET_EEPROM_WORDS  64  /* 93C46 */

#define BCR_TMAULOOP(S)  !!((S)->bcr[BCR_MC  ] & 0x4000)
#define BCR_APROMWE(S)   !!((S)->bcr[BCR_MC  ] & 0x0100)
#define BCR_DWIO(S)      !!((S)->bcr[BCR_BSBC] & 0x0080)
#define BCR_SSIZE32(S)   !!((S)->bcr[BCR_SWS ] & 0x0100)
#define BCR_SWSTYLE(S)     ((S)->bcr[BCR_SWS ] & 0x00FF)

typedef struct PCNetState_st PCNetState;

struct PCNetState_st {
    NICState *nic;
    NICConf conf;
    QEMUTimer *poll_timer;
    int rap, isr, lnkst;
    uint32_t rdra, tdra;
    uint8_t prom[16];
    uint16_t csr[128];
    uint16_t bcr[32];
    int xmit_pos;
    uint64_t timer;
    MemoryRegion mmio;
    uint8_t buffer[4096];
    qemu_irq irq;
    void (*phys_mem_read)(void *dma_opaque, hwaddr addr,
                         uint8_t *buf, int len, int do_bswap);
    void (*phys_mem_write)(void *dma_opaque, hwaddr addr,
                          uint8_t *buf, int len, int do_bswap);
    DeviceState *dma_opaque;
    int tx_busy;
    int looptest;
    /*
     * Am79C971 (PCnet-FAST) instead of the Am79C970A: its part ID, a
     * serial EEPROM the driver can read through BCR19, and an MII PHY
     * (National DP83840) behind BCR32-34. AIX's IBM 10/100 Mbps driver
     * (phxentdd) needs all three.
     */
    bool fast;
    struct _eeprom_t *eeprom;
    uint16_t mii_cas, mii_addr;
    uint16_t phy[32];
};

void pcnet_h_reset(void *opaque);
void pcnet_ioport_writew(void *opaque, uint32_t addr, uint32_t val);
uint32_t pcnet_ioport_readw(void *opaque, uint32_t addr);
void pcnet_ioport_writel(void *opaque, uint32_t addr, uint32_t val);
uint32_t pcnet_ioport_readl(void *opaque, uint32_t addr);
uint32_t pcnet_bcr_readw(PCNetState *s, uint32_t rap);
ssize_t pcnet_receive(NetClientState *nc, const uint8_t *buf, size_t size_);
void pcnet_set_link_status(NetClientState *nc);
void pcnet_common_init(DeviceState *dev, PCNetState *s, NetClientInfo *info);
extern const VMStateDescription vmstate_pcnet;
#endif
