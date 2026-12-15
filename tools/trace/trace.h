#ifndef AWEBIRD_TRACE_H
#define AWEBIRD_TRACE_H

#include <awebird/machine.h>
#include <stdio.h>

void trace_frame(void);
void trace_report(void);
void trace_audio_to(FILE *output);
void trace_audio_access(const awb_machine *machine, uint32_t pc, bool write,
                        uint8_t port, uint8_t value);
void trace_audio_frame(const awb_machine *machine, const awb_frame *frame, unsigned number);

#endif
