.intel_syntax noprefix
.text
.globl freecam_stub
.def freecam_stub; .scl 2; .type 32; .endef
.seh_proc freecam_stub
freecam_stub:
 push rcx
 .seh_stackalloc 8
 push rdx
 .seh_stackalloc 8
 push r8
 .seh_stackalloc 8
 push r9
 .seh_stackalloc 8
 push r10
 .seh_stackalloc 8
 push r11
 .seh_stackalloc 8
 push rax
 .seh_stackalloc 8
 sub rsp,0x80
 .seh_stackalloc 0x80
 .seh_endprologue
 movdqu [rsp+0x20],xmm0
 movdqu [rsp+0x30],xmm1
 movdqu [rsp+0x40],xmm2
 movdqu [rsp+0x50],xmm3
 movdqu [rsp+0x60],xmm4
 movdqu [rsp+0x70],xmm5
 call freecam_on_publish
 movdqu xmm0,[rsp+0x20]
 movdqu xmm1,[rsp+0x30]
 movdqu xmm2,[rsp+0x40]
 movdqu xmm3,[rsp+0x50]
 movdqu xmm4,[rsp+0x60]
 movdqu xmm5,[rsp+0x70]
 add rsp,0x80
 pop rax
 pop r11
 pop r10
 pop r9
 pop r8
 pop rdx
 pop rcx
 jmp qword ptr [rip+freecam_trampoline]
.seh_endproc
