
;--- implements IDirectDrawClipper
 
        .386
if ?FLAT        
        .MODEL FLAT, stdcall
else
        .MODEL SMALL, stdcall
endif
        option casemap:none
        option proc:private

        include winbase.inc
        include wingdi.inc
        include ddraw.inc
        include vesa32.inc
        include dddraw.inc
        include macros.inc

QueryInterface proto stdcall pThis:dword,refiid:dword,pObj:dword
AddRef         proto stdcall pThis:dword
Release        proto stdcall pThis:dword

DDCLIPPERVFT struct
pQueryInterface         dd ?
pAddRef                 dd ?
pRelease                dd ?
pGetClipList			dd ? ; :LPRECT, :LPRGNDATA, :LPDWORD
pGetHWnd				dd ? ; :ptr HWND
pInitialize				dd ? ; :LPDIRECTDRAW, :DWORD
pIsClipListChanged		dd ? ; :ptr BOOL
pSetClipList			dd ? ; :LPRGNDATA, :DWORD
pSetHWnd				dd ? ; :DWORD, :HWND
DDCLIPPERVFT ends


DDCLIPPER struct
vft      	dd ?
dwCnt    	dd ?
hwnd		dd ?
pClipRects	dd ?
dwClipCount	dd ?
DDCLIPPER ends

		.CONST
        
IID_IDirectDrawClipper	GUID <6C14DB85h,0A733h,11CEh,<0A5h,21h,00h,20h,0AFh,0Bh,0E5h,60h>>

vtable   label DDCLIPPERVFT
        dd QueryInterface,AddRef,Release
		dd GetClipList
		dd GetHWnd
		dd Initialize
		dd IsClipListChanged
		dd SetClipList
		dd SetHWnd

        .CODE

QueryInterface proc uses esi edi pThis:dword,pIID:dword,pObj:dword

        mov     edi,offset IID_IDirectDrawClipper
        mov     esi,pIID
        mov     ecx,4
        repz    cmpsd
        jz      found
        mov     ecx,pObj
        mov		dword ptr [ecx],0
        mov     eax,DDERR_INVALIDOBJECT
        jmp		exit
found:
		mov		eax, pThis
        mov     ecx, pObj
        mov     [ecx],eax
        invoke	AddRef, eax
        mov     eax,DD_OK
exit:   
		@strace	<"DirectDrawClipper::QueryInterface(", pThis, ")=", eax>
        ret
        align 4
QueryInterface endp

AddRef proc pThis:dword
		mov ecx, pThis
        mov eax, [ecx].DDCLIPPER.dwCnt
        inc [ecx].DDCLIPPER.dwCnt
		@strace	<"DirectDrawClipper::AddRef(", pThis, ")=", eax>
        ret
        align 4
AddRef endp

Release proc uses ebx pThis:dword
		mov ebx, pThis
        mov eax, [ebx].DDCLIPPER.dwCnt
        dec [ebx].DDCLIPPER.dwCnt
        .if (ZERO?)
			.if ([ebx].DDCLIPPER.pClipRects)
				invoke LocalFree, [ebx].DDCLIPPER.pClipRects
			.endif
        	invoke LocalFree, ebx
            xor eax, eax
        .endif
		@strace	<"DirectDrawClipper::Release(", pThis, ")=", eax>
        ret
        align 4
Release endp

GetClipList proc uses ebx esi edi pThis:dword, pRect:ptr RECT, pRgn:ptr RGNDATA, pdw:ptr DWORD
local	dwOutCount:dword
local	dwReq:dword
local	rcBnd:RECT

		mov ebx, pThis
		mov ecx, pdw
		.if (!ecx)
			mov eax, DDERR_INVALIDPARAMS
			jmp exit
		.endif
		mov eax, [ebx].DDCLIPPER.dwClipCount
		.if (!eax || ![ebx].DDCLIPPER.pClipRects)
			mov eax, DDERR_NOCLIPLIST
			jmp exit
		.endif
		mov edx, eax
		shl edx, 4
		add edx, sizeof RGNDATAHEADER
		mov dwReq, edx
		mov edi, pRgn
		.if (!edi)
			mov [ecx], edx
			mov eax, DD_OK
			jmp exit
		.endif
		.if (dword ptr [ecx] < edx)
			mov [ecx], edx
			mov eax, DDERR_REGIONTOOSMALL
			jmp exit
		.endif
		mov esi, [ebx].DDCLIPPER.pClipRects
		mov ecx, [ebx].DDCLIPPER.dwClipCount
		add edi, sizeof RGNDATAHEADER
		mov dwOutCount, 0
		mov rcBnd.left, 7FFFFFFFh
		mov rcBnd.top, 7FFFFFFFh
		mov rcBnd.right, 80000000h
		mov rcBnd.bottom, 80000000h
		.while (ecx)
			push ecx
			mov eax, [esi].RECT.left
			mov edx, [esi].RECT.top
			mov ecx, [esi].RECT.right
			push [esi].RECT.bottom
			.if (pRect)
				push esi
				mov esi, pRect
				.if (sdword ptr eax < [esi].RECT.left)
					mov eax, [esi].RECT.left
				.endif
				.if (sdword ptr edx < [esi].RECT.top)
					mov edx, [esi].RECT.top
				.endif
				.if (sdword ptr ecx > [esi].RECT.right)
					mov ecx, [esi].RECT.right
				.endif
				pop esi
			.endif
			pop ebx
			.if (pRect)
				push esi
				mov esi, pRect
				.if (sdword ptr ebx > [esi].RECT.bottom)
					mov ebx, [esi].RECT.bottom
				.endif
				pop esi
			.endif
			.if ((sdword ptr eax < ecx) && (sdword ptr edx < ebx))
				mov [edi].RECT.left, eax
				mov [edi].RECT.top, edx
				mov [edi].RECT.right, ecx
				mov [edi].RECT.bottom, ebx
				add edi, sizeof RECT
				inc dwOutCount
				.if (sdword ptr eax < rcBnd.left)
					mov rcBnd.left, eax
				.endif
				.if (sdword ptr edx < rcBnd.top)
					mov rcBnd.top, edx
				.endif
				.if (sdword ptr ecx > rcBnd.right)
					mov rcBnd.right, ecx
				.endif
				.if (sdword ptr ebx > rcBnd.bottom)
					mov rcBnd.bottom, ebx
				.endif
			.endif
			add esi, sizeof RECT
			pop ecx
			dec ecx
		.endw
		.if (!dwOutCount)
			mov rcBnd.left, 0
			mov rcBnd.top, 0
			mov rcBnd.right, 0
			mov rcBnd.bottom, 0
		.endif
		mov edi, pRgn
		mov [edi].RGNDATAHEADER.dwSize, sizeof RGNDATAHEADER
		mov [edi].RGNDATAHEADER.iType, 1
		mov eax, dwOutCount
		mov [edi].RGNDATAHEADER.nCount, eax
		shl eax, 4
		mov [edi].RGNDATAHEADER.nRgnSize, eax
		mov edx, rcBnd.left
		mov [edi].RGNDATAHEADER.rcBound.left, edx
		mov edx, rcBnd.top
		mov [edi].RGNDATAHEADER.rcBound.top, edx
		mov edx, rcBnd.right
		mov [edi].RGNDATAHEADER.rcBound.right, edx
		mov edx, rcBnd.bottom
		mov [edi].RGNDATAHEADER.rcBound.bottom, edx
		add eax, sizeof RGNDATAHEADER
		mov ecx, pdw
		mov [ecx], eax
		mov eax, DD_OK
exit:
		@strace	<"DirectDrawClipper::GetClipList(", pThis, ")=", eax>
        ret
        align 4
GetClipList endp

GetHWnd proc pThis:dword, phwnd:ptr HWND
		mov ecx, pThis
        mov edx, phwnd
        mov eax, [ecx].DDCLIPPER.hwnd
        mov [edx], eax
		mov eax, DD_OK
		@strace	<"DirectDrawClipper::GetHWnd(", pThis, ", ", phwnd, ")=", eax>
        ret
        align 4
GetHWnd endp

Initialize proc pThis:dword, lpDD:LPDIRECTDRAW, dw1:DWORD
		mov eax, DD_OK
		@strace	<"DirectDrawClipper::Initialize(", pThis, ")=", eax>
        ret
        align 4
Initialize endp

IsClipListChanged proc pThis:dword, pBool:ptr BOOL
		mov ecx, pBool
		.if (ecx)
			mov dword ptr [ecx], 0
		.endif
		mov eax, DD_OK
		@strace	<"DirectDrawClipper::IsClipListChanged(", pThis, ")=", eax>
        ret
        align 4
IsClipListChanged endp

SetClipList proc uses ebx esi edi pThis:dword, lpRgnData:ptr RGNDATA, dw1:DWORD
		mov ebx, pThis
		xor ecx, ecx
		xchg ecx, [ebx].DDCLIPPER.pClipRects
		mov [ebx].DDCLIPPER.dwClipCount, 0
		.if (ecx)
			invoke LocalFree, ecx
		.endif
		mov esi, lpRgnData
		.if (!esi)
			mov eax, DD_OK
			jmp exit
		.endif
		.if (([esi].RGNDATAHEADER.dwSize != sizeof RGNDATAHEADER) || ([esi].RGNDATAHEADER.iType != 1))
			mov eax, DDERR_INVALIDCLIPLIST
			jmp exit
		.endif
		mov ecx, [esi].RGNDATAHEADER.nCount
		.if (!ecx)
			mov eax, DD_OK
			jmp exit
		.endif
		mov eax, ecx
		shl eax, 4
		push ecx
		push eax
		invoke LocalAlloc, LMEM_FIXED, eax
		pop edx
		pop ecx
		.if (!eax)
			mov eax, DDERR_OUTOFMEMORY
			jmp exit
		.endif
		mov [ebx].DDCLIPPER.pClipRects, eax
		mov [ebx].DDCLIPPER.dwClipCount, ecx
		mov edi, eax
		add esi, sizeof RGNDATAHEADER
		mov ecx, edx
		shr ecx, 2
		rep movsd
		mov eax, DD_OK
exit:
		@strace	<"DirectDrawClipper::SetClipList(", pThis, ")=", eax>
        ret
        align 4
SetClipList endp

DDClipper_GetRects proc public pThis:dword, ppRects:ptr dword, pCount:ptr dword
		mov ecx, pThis
		.if (ecx)
			mov edx, ppRects
			.if (edx)
				mov eax, [ecx].DDCLIPPER.pClipRects
				mov [edx], eax
			.endif
			mov edx, pCount
			.if (edx)
				mov eax, [ecx].DDCLIPPER.dwClipCount
				mov [edx], eax
			.endif
		.else
			mov edx, ppRects
			.if (edx)
				mov dword ptr [edx], 0
			.endif
			mov edx, pCount
			.if (edx)
				mov dword ptr [edx], 0
			.endif
		.endif
		ret
		align 4
DDClipper_GetRects endp

SetHWnd proc pThis:dword, dwFlags:DWORD, hwnd:DWORD
		mov ecx, pThis
        mov edx, hwnd
        mov [ecx].DDCLIPPER.hwnd, edx
		mov eax, DD_OK
		@strace	<"DirectDrawClipper::SetHWnd(", pThis, ", ", dwFlags, ", ", hwnd, ")=", eax>
        ret
        align 4
SetHWnd endp

Create@DDClipper proc public uses ebx lpDD:LPDIRECTDRAW

		@strace	<"Create@DirectDrawClipper()">
        invoke	LocalAlloc, LMEM_FIXED or LMEM_ZEROINIT, sizeof DDCLIPPER
        and     eax,eax
        jz      error
        mov     ebx,eax
        mov     [ebx].DDCLIPPER.vft, offset vtable
        mov     [ebx].DDCLIPPER.dwCnt, 1
        mov		eax, ebx
        ret
error:
		ret
        align 4

Create@DDClipper endp

        END

