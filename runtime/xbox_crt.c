/* xbox_crt.c - small CRT gaps between modern MSVC and RXDK's runtime library.
 *
 * Modern MSVC compiles float->integer casts (with /arch:SSE) into calls to
 * _ftol2_sse, which RXDK's older libcmt does not have. This is the same
 * contract: convert st(0) to a 64-bit integer in edx:eax, truncating toward
 * zero, and pop st(0).
 */
#if defined(_MSC_VER) && defined(_M_IX86) && defined(_XBOX)

__declspec(naked) void _ftol2_sse(void)
{
    __asm {
        sub     esp, 12
        fnstcw  word ptr [esp]          ; save the control word
        mov     ax, word ptr [esp]
        or      ax, 0C00h               ; rounding control = truncate
        mov     word ptr [esp + 2], ax
        fldcw   word ptr [esp + 2]
        fistp   qword ptr [esp + 4]     ; convert and pop st(0)
        fldcw   word ptr [esp]          ; restore
        mov     eax, dword ptr [esp + 4]
        mov     edx, dword ptr [esp + 8]
        add     esp, 12
        ret
    }
}

#else
typedef int xbox_crt_unused;           /* keep the translation unit non-empty elsewhere */
#endif
