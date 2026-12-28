; ==============================================================================
; Src/SB16/hx_irq_stub.asm
;
; Protected-mode IRQ trampoline and register-ABI MIDIPROCS wrappers for the
; HX-DOS-X C Unified Audio HAL (SB16.DLL).
; ==============================================================================

		.386
		.MODEL FLAT, stdcall
		option casemap:none

		include sb16int.inc

externdef c hx_audio_isr_dispatch:PROTO C
externdef c hx_gus_midi_reset_c:PROTO C
externdef c hx_gus_midi_read_data_c:PROTO C
externdef c hx_gus_midi_write_data_c:PROTO C :DWORD
externdef c hx_gus_midi_write_cmd_c:PROTO C :DWORD
externdef c hx_gus_midi_write_short_c:PROTO C :DWORD
externdef c hx_sb_mpu_reset_c:PROTO C
externdef c hx_sb_mpu_read_data_c:PROTO C
externdef c hx_sb_mpu_write_data_c:PROTO C :DWORD
externdef c hx_sb_mpu_write_cmd_c:PROTO C :DWORD
externdef c hx_sb_mpu_write_short_c:PROTO C :DWORD

		.DATA

		align 16
g_isr_old_esp	dd 0
g_isr_old_ss	dw 0
g_isr_old_pad	dw 0

		align 16
g_isr_stack	db 4096 dup (0)
g_isr_stack_top	label dword

		.CODE

hx_irq_trampoline proc c public
		pushad
		push ds
		push es
		mov ds, cs:[g_csalias]
		mov eax, ds
		mov es, eax
		mov cx, ss
		cmp cx, ax
		je short already_flat
		mov [g_isr_old_esp], esp
		mov [g_isr_old_ss], cx
		mov ss, ax
		mov esp, offset g_isr_stack_top
		cld
		call hx_audio_isr_dispatch
		lss esp, fword ptr [g_isr_old_esp]
		jmp short isr_done
already_flat:
		cld
		call hx_audio_isr_dispatch
isr_done:
		pop es
		pop ds
		popad
		iretd
		align 4
hx_irq_trampoline endp

; --- Register-ABI GF1 Wavetable MIDI wrappers for GUS / GUS MAX ---

hx_gus_midi_reset_stub proc c public
		call hx_gus_midi_reset_c
		ret
		align 4
hx_gus_midi_reset_stub endp

hx_gus_midi_read_stub proc c public
		call hx_gus_midi_read_data_c
		ret
		align 4
hx_gus_midi_read_stub endp

hx_gus_midi_write_data_stub proc c public
		movzx eax, al
		push eax
		call hx_gus_midi_write_data_c
		add esp, 4
		ret
		align 4
hx_gus_midi_write_data_stub endp

hx_gus_midi_write_cmd_stub proc c public
		movzx eax, al
		push eax
		call hx_gus_midi_write_cmd_c
		add esp, 4
		ret
		align 4
hx_gus_midi_write_cmd_stub endp

hx_gus_midi_write_short_stub proc c public
		push eax
		call hx_gus_midi_write_short_c
		add esp, 4
		ret
		align 4
hx_gus_midi_write_short_stub endp

; --- Register-ABI MPU-401 wrappers for SB16 fallback (WINMM/MIDIOUT.ASM) ---

hx_sb_mpu_reset_stub proc c public
		call hx_sb_mpu_reset_c
		ret
		align 4
hx_sb_mpu_reset_stub endp

hx_sb_mpu_read_stub proc c public
		call hx_sb_mpu_read_data_c
		ret
		align 4
hx_sb_mpu_read_stub endp

hx_sb_mpu_write_data_stub proc c public
		movzx eax, al
		push eax
		call hx_sb_mpu_write_data_c
		add esp, 4
		ret
		align 4
hx_sb_mpu_write_data_stub endp

hx_sb_mpu_write_cmd_stub proc c public
		movzx eax, al
		push eax
		call hx_sb_mpu_write_cmd_c
		add esp, 4
		ret
		align 4
hx_sb_mpu_write_cmd_stub endp

hx_sb_mpu_write_short_stub proc c public
		push eax
		call hx_sb_mpu_write_short_c
		add esp, 4
		ret
		align 4
hx_sb_mpu_write_short_stub endp

		END
