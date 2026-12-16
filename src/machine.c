#include "machine_internal.h"

#include <stdlib.h>
#include <string.h>

static void *allocate_default(void *context, size_t bytes)
{
    (void)context;
    return malloc(bytes);
}

static void deallocate_default(void *context, void *allocation)
{
    (void)context;
    free(allocation);
}

awb_machine *awb_create(const awb_allocator *allocator)
{
    awb_allocator use = {allocate_default, deallocate_default, NULL};
    if (allocator) {
        if (!allocator->allocate || !allocator->deallocate) return NULL;
        use = *allocator;
    }
    awb_machine *m = use.allocate(use.context, sizeof(*m));
    if (m) {
        memset(m, 0, sizeof(*m));
        m->allocator = use;
    }
    return m;
}

void awb_destroy(awb_machine *m)
{
    if (!m) return;
    if (m->large_rom) m->allocator.deallocate(m->allocator.context, m->large_rom);
    m->allocator.deallocate(m->allocator.context, m);
}

void awb_set_headphones_connected(awb_machine *m, bool connected)
{
    if (m) m->headphones_connected = connected;
}

bool awb_is_portrait(const awb_machine *m)
{
    return m && m->portrait;
}

awb_execution awb_get_execution(const awb_machine *m)
{
    return m ? m->execution : (awb_execution){0};
}

awb_boot awb_get_boot(const awb_machine *m)
{
    return m ? m->boot : (awb_boot){0};
}

const uint32_t *awb_color_pixels(const awb_machine *m)
{
    return m && m->sphinx ? m->color_pixels : NULL;
}

static unsigned line_compare(uint8_t configured)
{
#ifdef AWB_TEST_DELAY_LINE_IRQ
    return (unsigned)configured + 1;
#else
    return configured;
#endif
}

static void begin_line(awb_machine *m)
{
    unsigned requested = m->line == line_compare(m->ports[0x03]) ? IRQ_LINE_MATCH : 0;
    if (m->line == AWB_HEIGHT) {
        requested |= IRQ_VBLANK;
        awb_latch_sprites(m);
    }
    m->ports[0xb4] |= (uint8_t)(requested & m->ports[0xb2]);
    if (m->line < AWB_HEIGHT) awb_render_line(m);
}

static void tick_hblank_timer(awb_machine *m)
{
    unsigned counter = m->ports[HBLANK_COUNTER_LO] | (unsigned)m->ports[HBLANK_COUNTER_HI] << 8;
    if (!counter) return;
    if (--counter == 0) {
        m->ports[0xb4] |= (uint8_t)(m->ports[0xb2] & IRQ_HBLANK_TIMER);
        if (m->ports[TIMER_CONTROL] & HBLANK_REPEAT)
            counter = m->ports[HBLANK_RELOAD_LO] | (unsigned)m->ports[HBLANK_RELOAD_HI] << 8;
    }
    /* The enable bit gates writeback. An expiry at count one can still latch. */
    if (m->ports[TIMER_CONTROL] & HBLANK_COUNTDOWN) {
        m->ports[HBLANK_COUNTER_LO] = (uint8_t)counter;
        m->ports[HBLANK_COUNTER_HI] = (uint8_t)(counter >> 8);
    }
}

awb_status awb_run_frame(awb_machine *m, uint32_t buttons, const awb_frame **frame)
{
    if (!frame) return AWB_INVALID_ARGUMENT;
    *frame = NULL;
    if (!m || (buttons & ~AWB_BUTTON_MASK)) return AWB_INVALID_ARGUMENT;
    if (!m->loaded) return AWB_NOT_LOADED;
    if (m->faulted) return AWB_UNSUPPORTED_OPCODE;

    m->buttons = buttons;
    m->audio_index = 0;
    do {
        if (m->dot == 0) begin_line(m);
        if (m->dot == AWB_WIDTH) tick_hblank_timer(m);
        if (m->cycles_left || !awb_tick_dma(m)) {
            if (!m->cycles_left) {
                m->cycles_left = awb_cpu_step(m);
                if (!m->cycles_left) {
                    m->faulted = true;
                    return AWB_UNSUPPORTED_OPCODE;
                }
            }
            --m->cycles_left;
        }
        ++m->execution.clocks;
        awb_tick_audio(m);
        if (++m->dot == LINE_CLOCKS) {
            m->dot = 0;
            m->line = (m->line + 1) % FRAME_LINES;
        }
    } while (m->line != 0 || m->dot != 0);
    *frame = &m->frame;
    return AWB_OK;
}
