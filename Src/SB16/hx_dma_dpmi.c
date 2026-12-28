#include "audio_hal.h"

/* 8237 ISA DMA page register lookup table for channels 0..7 */
static const uint8_t g_dma_page_reg[8] = {
    0x87u, 0x83u, 0x81u, 0x82u, 0x8Fu, 0x8Bu, 0x89u, 0x8Au
};

HX_NO_SSE int32_t hx_dpmi_alloc_dma(hx_audio_state_t *st) {
    if (st->dos_sel != 0u) {
        return 1;
    }

    /* Try 64KB DOS alloc to carve a 32KB block that never crosses a 64KB boundary:
     *   [0x0000..0x4000) dma_buf (16KB ring buffer, ABI unchanged)
     *   [0x4000..0x6000) gf1_stage_l (8KB async GF1 DRAM DMA staging, 32B aligned)
     *   [0x6000..0x8000) gf1_stage_r (8KB async GF1 DRAM DMA staging, 32B aligned)
     */
    uint32_t req_size = 2u * HX_DMABUF_SIZE;
    uint16_t paras = (uint16_t)((2u * req_size) >> 4);
    uint16_t seg = 0;
    uint16_t sel = 0;
    uint8_t  failed = 0;

    __asm__ volatile(
        "movw $0x0100, %%ax\n\t"
        "int $0x31\n\t"
        "setc %0\n\t"
        : "=qm"(failed), "=a"(seg), "=d"(sel)
        : "b"(paras)
        : "cc", "memory"
    );

    if (failed || sel == 0u) {
        /* Fallback to 16KB-only DMA buffer (PIO fallback for GF1) */
        req_size = HX_DMABUF_SIZE;
        paras = (uint16_t)((2u * req_size) >> 4);
        seg = 0;
        sel = 0;
        failed = 0;
        __asm__ volatile(
            "movw $0x0100, %%ax\n\t"
            "int $0x31\n\t"
            "setc %0\n\t"
            : "=qm"(failed), "=a"(seg), "=d"(sel)
            : "b"(paras)
            : "cc", "memory"
        );
        if (failed || sel == 0u) {
            return 0;
        }
    }

    uint32_t raw_phys = ((uint32_t)seg) << 4;
    uint32_t start    = raw_phys;

    /* Align past a 64KB boundary so neither 8-bit (64KB) nor 16-bit (128KB) DMA wraps. */
    if ((raw_phys >> 16) != ((raw_phys + req_size - 1u) >> 16)) {
        start = (raw_phys + 0xFFFFu) & ~0xFFFFu;
    }

    uint32_t end = start + req_size;
    uint16_t new_paras = (uint16_t)((end - raw_phys) >> 4);

    __asm__ volatile(
        "movw $0x0102, %%ax\n\t"
        "int $0x31\n\t"
        :: "b"(new_paras), "d"(sel)
        : "eax", "cc", "memory"
    );

    st->dos_sel          = (uint32_t)sel;
    st->dma_phys         = start;
    st->dma_buf.pStart   = start;
    st->dma_buf.pCsr     = start;
    st->dma_buf.pEnd     = start + HX_DMABUF_SIZE;
    st->dma_buf.dwSize   = 0u;
    st->dma_size         = HX_DMABUF_SIZE;
    st->dma_free         = HX_DMABUF_SIZE;
    if (req_size >= 2u * HX_DMABUF_SIZE) {
        st->gf1_stage_l = start + HX_DMABUF_SIZE;
        st->gf1_stage_r = start + HX_DMABUF_SIZE + 0x2000u;
    } else {
        st->gf1_stage_l = 0u;
        st->gf1_stage_r = 0u;
    }
    return 1;
}

HX_NO_SSE void hx_dpmi_free_dma(hx_audio_state_t *st) {
    if (st->dos_sel != 0u) {
        uint16_t sel = (uint16_t)st->dos_sel;
        st->dma_buf.pStart = 0xF0000u; /* safe fallback matching SNDBLAST.ASM */
        st->dma_buf.pCsr   = 0xF0000u;
        st->dma_buf.pEnd   = 0xF0000u;
        st->dos_sel        = 0u;
        st->gf1_stage_l    = 0u;
        st->gf1_stage_r    = 0u;

        __asm__ volatile(
            "movw $0x0101, %%ax\n\t"
            "int $0x31\n\t"
            :: "d"(sel)
            : "eax", "cc", "memory"
        );
    }
}

HX_NO_SSE uint8_t hx_irq_to_intvec(uint8_t irq) {
    uint16_t pic_bases = 0;
    __asm__ volatile(
        "pushl %%ebx\n\t"
        "movw $0x0400, %%ax\n\t"
        "int $0x31\n\t"
        "popl %%ebx\n\t"
        : "=d"(pic_bases)
        :
        : "eax", "ecx", "cc"
    );
    uint8_t master_base = (uint8_t)(pic_bases >> 8);
    uint8_t slave_base  = (uint8_t)(pic_bases & 0xFFu);
    return (irq < 8u) ? (uint8_t)(master_base + irq) : (uint8_t)(slave_base + (irq - 8u));
}

HX_NO_SSE int32_t hx_irq_install(hx_audio_state_t *st, uint8_t irq) {
    if (st->irq_installed) {
        return 1;
    }

    uint8_t vec = hx_irq_to_intvec(irq);
    uint16_t old_sel = 0;
    uint32_t old_off = 0;
    uint16_t my_cs = 0;

    __asm__ volatile("movw %%cs, %0" : "=r"(my_cs));

    /* Use "S" (esi) so operand access never shifts with pushl %ebx. */
    __asm__ volatile(
        "pushl %%ebx\n\t"
        "movl %2, %%ebx\n\t"
        "movw $0x0204, %%ax\n\t"
        "int $0x31\n\t"
        "popl %%ebx\n\t"
        : "=c"(old_sel), "=d"(old_off)
        : "S"((uint32_t)vec)
        : "eax", "cc"
    );

    uint8_t failed = 0;
    __asm__ volatile(
        "pushl %%ebx\n\t"
        "movl %1, %%ebx\n\t"
        "movw $0x0205, %%ax\n\t"
        "int $0x31\n\t"
        "setc %0\n\t"
        "popl %%ebx\n\t"
        : "=qm"(failed)
        : "S"((uint32_t)vec), "c"(my_cs), "d"((uint32_t)&hx_irq_trampoline)
        : "eax", "cc", "memory"
    );

    if (failed) {
        return 0;
    }

    uint16_t pic_port = (irq < 8u) ? 0x21u : 0xA1u;
    uint8_t  pic_mask = (uint8_t)(1u << (irq & 7u));
    uint8_t  cur_mask = hx_inb(pic_port);

    st->irq              = irq;
    st->pic_port         = pic_port;
    st->pic_mask         = pic_mask;
    st->old_pic_bit      = (uint8_t)(cur_mask & pic_mask);
    st->old_irq_sel      = old_sel;
    st->old_irq_off      = old_off;
    st->cascade_unmasked = 0u;

    /* For slave PIC IRQs (8..15), ensure IRQ2 cascade line on master PIC is unmasked. */
    if (irq >= 8u) {
        uint8_t m = hx_inb(0x21u);
        st->old_cascade_bit = (uint8_t)(m & 0x04u);
        if (m & 0x04u) {
            hx_outb(0x21u, (uint8_t)(m & ~0x04u));
            st->cascade_unmasked = 1u;
        }
    }

    hx_outb(pic_port, (uint8_t)(cur_mask & ~pic_mask));
    st->irq_installed = 1u;
    return 1;
}

HX_NO_SSE void hx_irq_uninstall(hx_audio_state_t *st) {
    if (!st->irq_installed) {
        return;
    }

    uint32_t eflags = hx_irq_save_cli();

    uint8_t cur_mask = hx_inb(st->pic_port);
    hx_outb(st->pic_port, (uint8_t)((cur_mask & ~st->pic_mask) | st->old_pic_bit));

    if (st->cascade_unmasked) {
        uint8_t m = hx_inb(0x21u);
        hx_outb(0x21u, (uint8_t)((m & ~0x04u) | st->old_cascade_bit));
        st->cascade_unmasked = 0u;
    }

    uint8_t vec = hx_irq_to_intvec(st->irq);
    __asm__ volatile(
        "pushl %%ebx\n\t"
        "movl %0, %%ebx\n\t"
        "movw $0x0205, %%ax\n\t"
        "int $0x31\n\t"
        "popl %%ebx\n\t"
        :: "S"((uint32_t)vec), "c"(st->old_irq_sel), "d"(st->old_irq_off)
        : "eax", "cc", "memory"
    );

    st->old_irq_sel   = 0u;
    st->old_irq_off   = 0u;
    st->irq_installed = 0u;

    hx_irq_restore(eflags);
}

HX_NO_SSE void hx_pic_eoi(uint8_t irq) {
    if (irq >= 8u) {
        hx_outb(0xA0u, 0x20u);
    }
    hx_outb(0x20u, 0x20u);
}

HX_NO_SSE void hx_dma_mask_channel(uint8_t ch) {
    uint8_t c = (uint8_t)(ch & 7u);
    if (c < 4u) {
        hx_outb(0x0Au, (uint8_t)(c | 0x04u));
    } else {
        hx_outb(0xD4u, (uint8_t)((c - 4u) | 0x04u));
    }
}

HX_NO_SSE void hx_dma_program_8237(uint8_t ch, uint32_t phys, uint32_t byte_len,
                                   uint8_t autoinit, uint8_t is_capture) {
    uint8_t c = (uint8_t)(ch & 7u);
    /* 8237 naming: 0x08 = memory->device (playback), 0x04 = device->memory (capture) */
    uint8_t dir_bit  = is_capture ? 0x04u : 0x08u;
    uint8_t auto_bit = autoinit   ? 0x10u : 0x00u;
    uint8_t mode     = (uint8_t)(0x40u | auto_bit | dir_bit | (c & 3u));

    if (c < 4u) {
        uint16_t addr_port  = (uint16_t)(c * 2u);
        uint16_t count_port = (uint16_t)(addr_port + 1u);
        uint16_t count      = (uint16_t)(byte_len - 1u);

        hx_outb(0x0Au, (uint8_t)(c | 0x04u));
        hx_outb(0x0Cu, 0x00u);
        hx_outb(0x0Bu, mode);
        hx_outb(g_dma_page_reg[c], (uint8_t)((phys >> 16) & 0xFFu));
        hx_outb(addr_port, (uint8_t)(phys & 0xFFu));
        hx_outb(addr_port, (uint8_t)((phys >> 8) & 0xFFu));
        hx_outb(count_port, (uint8_t)(count & 0xFFu));
        hx_outb(count_port, (uint8_t)((count >> 8) & 0xFFu));
        hx_outb(0x0Au, c);
    } else {
        uint8_t  hc         = (uint8_t)(c - 4u);
        uint16_t addr_port  = (uint16_t)(0xC0u + hc * 4u);
        uint16_t count_port = (uint16_t)(addr_port + 2u);
        uint16_t word_addr  = (uint16_t)((phys >> 1) & 0xFFFFu);
        uint16_t word_cnt   = (uint16_t)((byte_len >> 1) - 1u);

        hx_outb(0xD4u, (uint8_t)(hc | 0x04u));
        hx_outb(0xD8u, 0x00u);
        hx_outb(0xD6u, mode);
        hx_outb(g_dma_page_reg[c], (uint8_t)((phys >> 16) & 0xFEu));
        hx_outb(addr_port, (uint8_t)(word_addr & 0xFFu));
        hx_outb(addr_port, (uint8_t)((word_addr >> 8) & 0xFFu));
        hx_outb(count_port, (uint8_t)(word_cnt & 0xFFu));
        hx_outb(count_port, (uint8_t)((word_cnt >> 8) & 0xFFu));
        hx_outb(0xD4u, hc);
    }
}

HX_NO_SSE uint32_t hx_dma_current_offset(uint8_t ch, uint32_t phys, uint32_t dma_size) {
    uint8_t c = (uint8_t)(ch & 7u);
    uint32_t cur = 0u;
    uint32_t base = 0u;

    if (c < 4u) {
        uint16_t addr_port = (uint16_t)(c * 2u);
        hx_outb(0x0Cu, 0x00u);
        uint8_t lo = hx_inb(addr_port);
        uint8_t hi = hx_inb(addr_port);
        cur  = ((uint32_t)hi << 8) | (uint32_t)lo;
        base = phys & 0xFFFFu;
    } else {
        uint16_t addr_port = (uint16_t)(0xC0u + (c - 4u) * 4u);
        hx_outb(0xD8u, 0x00u);
        uint8_t lo = hx_inb(addr_port);
        uint8_t hi = hx_inb(addr_port);
        cur  = (((uint32_t)hi << 8) | (uint32_t)lo) << 1;
        base = phys & 0x1FFFFu;
    }

    if (cur < base) {
        return 0u;
    }
    uint32_t off = cur - base;
    return (off < dma_size) ? off : (dma_size - 1u);
}
