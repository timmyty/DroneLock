EXTERN freecam_on_publish:PROC
EXTERN freecam_trampoline:QWORD
.code
freecam_stub PROC FRAME
 push rcx
 .allocstack 8
 push rdx
 .allocstack 8
 push r8
 .allocstack 8
 push r9
 .allocstack 8
 push r10
 .allocstack 8
 push r11
 .allocstack 8
 push rax
 .allocstack 8
 sub rsp,80h
 .allocstack 80h
 .endprolog
 movdqu [rsp+20h],xmm0
 movdqu [rsp+30h],xmm1
 movdqu [rsp+40h],xmm2
 movdqu [rsp+50h],xmm3
 movdqu [rsp+60h],xmm4
 movdqu [rsp+70h],xmm5
 call freecam_on_publish
 movdqu xmm0,[rsp+20h]
 movdqu xmm1,[rsp+30h]
 movdqu xmm2,[rsp+40h]
 movdqu xmm3,[rsp+50h]
 movdqu xmm4,[rsp+60h]
 movdqu xmm5,[rsp+70h]
 add rsp,80h
 pop rax
 pop r11
 pop r10
 pop r9
 pop r8
 pop rdx
 pop rcx
 jmp QWORD PTR [freecam_trampoline]
freecam_stub ENDP
END
