; Feeds touchpad packets to the driver code. Input: tick (4 bytes) and packet (6 bytes). Output: tick and the 5 values of the mouse event.
format ELF executable 3
entry go
include 'drivers/struct.inc'
include 'drivers/proc32.inc'
MT_SYNAPTICS equ 5
segment readable writeable executable
go:
        mov eax,3
        xor ebx,ebx
        mov ecx,rec
        mov edx,10
        int 0x80
        cmp eax,10
        jne .end
        xor esi,esi
@@:     mov al,[rec+4+esi]
        push esi
        call synaptics_byte
        pop esi
        inc esi
        cmp esi,6
        jb @b
        jmp go
.end:   mov eax,1
        xor ebx,ebx
        int 0x80
proc ticks
        mov eax,dword [rec]
        ret
endp
proc smd stdcall uses ebx ecx edx, a,b,c,d,e
        mov eax,dword [rec]
        mov [out_],eax
        mov eax,[a]
        mov [out_+4],eax
        mov eax,[b]
        mov [out_+8],eax
        mov eax,[c]
        mov [out_+12],eax
        mov eax,[d]
        mov [out_+16],eax
        mov eax,[e]
        mov [out_+20],eax
        mov eax,4
        mov ebx,1
        mov ecx,out_
        mov edx,24
        int 0x80
        ret
endp
mouse_cmd: mouse_read: ret
include 'drivers/mouse/ps2mouse4d/ps2m_synaptics.inc'
align 4
GetTimerTicks dd ticks
SetMouseData dd smd
mouse_byte dd 0
XMoving dd 0
YMoving dd 0
ButtonState dd 0
out_ rd 6
rec rb 16
