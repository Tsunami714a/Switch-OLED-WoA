/* SPDX-License-Identifier: MIT
 * GDI shadow and ordinary window copies. B0B5 pitch-linear encoding follows NVK's
 * copy engine; VidMm owns the virtual mappings and allocation residency.
 */
#include "present.h"
#include "allocation.h"
#include "adapter.h"
#include "work_queue.h"
#include "../core/present_blit.h"
#include "../platform/t214_resources.h"
#include "../platform/t214_dc.h"
extern void TgGpuRecordValue(const char *,long);

#define PRESENT_MAGIC 0x50724754u
#define WINDOW_COPY_MAGIC 0x57634754u
#define SNAPSHOT_TAG 0x53674754u
typedef struct {
    UINT Magic,Bytes;
    TG_GPU_CONTEXT *Context;
    PVOID CpuAddress;
    UINT64 GpuAddress;
} PRESENT_BUFFER;
C_ASSERT(sizeof(PRESENT_BUFFER)<=sizeof(TG_GPU_QUEUE_ENTRY));

/* Private command bytes belong to this OS-generated DMA packet. No open
 * handle or CPU pointer from the encoding DDI survives on the window path. */
typedef struct {
    UINT Magic, Bytes;
    UINT64 GpuAddress;
} WINDOW_COPY_BUFFER;
/* Ordinary context private storage includes at least one queue entry. */
C_ASSERT(sizeof(WINDOW_COPY_BUFFER) + TG_GPU_PRESENT_COPY_MAX_WORDS * sizeof(UINT) <= sizeof(TG_GPU_QUEUE_ENTRY));

static struct tg_gpu_blit_rect blit_rect(RECT r)
{
    return (struct tg_gpu_blit_rect){r.left,r.top,r.right,r.bottom};
}
static BOOLEAN surface_va(TG_GPU_CONTEXT *c,UINT64 va,UINT64 bytes)
{
    const UINT64 internal=c->Device->Process->Internal.Base;
    return va && !(va&3) && va<TG_GPU_VA_LIMIT && bytes && bytes<=TG_GPU_VA_LIMIT-va &&
        (va+bytes<=internal || va>=internal+TG_GPU_INTERNAL_COVERAGE);
}

NTSTATUS APIENTRY TgGpuDdiPresent(HANDLE context,DXGKARG_PRESENT *a)
{
    TG_GPU_CONTEXT *c=context;
    PAGED_CODE();
    if(c&&c->Device&&c->Device->Engine) {
        TG_GPU_ADAPTER *ad=(TG_GPU_ADAPTER *)c->Device->Engine;
        TgGpuRecordValue("PresentCalls",(long)InterlockedIncrement(&ad->Dock.PresentCalls));
        ad->Dock.PresentSource=-1;
        if(a&&a->Flags.FlipWithMultiPlaneOverlay) {
            const DXGK_PRESENTMULTIPLANEOVERLAYINFO *mi=a->pPresentMultiPlaneOverlayInfo;
            if(mi) ad->Dock.PresentSource=(LONG)mi->VidPnSourceId;
        }
        ad->Dock.PresentGdi=(c->Flags.GdiContext!=0)?1:0;
        ad->Dock.PresentPid=(LONG)(ULONG_PTR)PsGetCurrentProcessId();
        if(a) {
            if(ad->Dock.PresentSource==0) (VOID)InterlockedIncrement(&ad->Dock.PresentSource0Calls);
            else if(ad->Dock.PresentSource==1) (VOID)InterlockedIncrement(&ad->Dock.PresentSource1Calls);
            if(ad->Dock.Selected) (VOID)InterlockedIncrement(&ad->Dock.PresentExternalCalls);
        }
        TgGpuRecordValue("PresentSource",ad->Dock.PresentSource);
        TgGpuRecordValue("PresentGdi",ad->Dock.PresentGdi);
        TgGpuRecordValue("PresentPid",ad->Dock.PresentPid);
        TgGpuRecordValue("PresentSource0Calls",(long)ad->Dock.PresentSource0Calls);
        TgGpuRecordValue("PresentSource1Calls",(long)ad->Dock.PresentSource1Calls);
        TgGpuRecordValue("PresentExternalCalls",(long)ad->Dock.PresentExternalCalls);
    }
    TgGpuRecordValue("PresentFlags",a?(long)a->Flags.Value:-1);
    TgGpuRecordValue("PresentDma",(a&&a->pDmaBuffer)?1:0);
    TgGpuRecordValue("PresentFlip",(a&&a->Flags.Flip)?1:0);
    if(c&&c->Device&&c->Device->Engine) {
        TG_GPU_ADAPTER *ad=(TG_GPU_ADAPTER *)c->Device->Engine;
        ad->Dock.PresentBltLast=(a&&a->Flags.Blt)?1:0;
        ad->Dock.PresentWindowLast=(a&&!c->Flags.GdiContext)?1:0;
    }
    if(!a)return STATUS_INVALID_PARAMETER;
    /* NoWait keeps the GPU pipeline running while the scheduler performs
     * the VSync MMIO flip. This no-DMA path emits no GPU wait commands. */
    /* A flip binds already oriented storage. Rotate is a Blt operation and
     * must execute the copy below, not turn into a no-DMA success receipt. */
    const DXGK_PRESENTFLAGS flips={.Flip=1,.FlipWithNoWait=1,
        .FlipWithMultiPlaneOverlay=1,.RedirectedFlip=1};
    /* Dxgkrnl's MPO submit path passes NULL hContext for an MMIO flip
     * (22621.2792: SubmitPresentMultiPlaneOverlays3 -> DdiPresent).
     * There is no DMA work here. The scheduled panel DDI still validates
     * allocation residency/layout and reports completion only after latch. */
    if(a->Flags.Flip && !(a->Flags.Value&~flips.Value) && !a->pDmaBuffer && !a->MultipassOffset) {
        /* 39.30: external and internal flips use the same path. The actual
         * scanout switch is performed by the scheduler's scheduled
         * set_primary / set_primary_mpo call, which ends in flip() ->
         * TgGpuDockFlip. 39.23-39.29's A/B/C modes flipped stale addresses
         * from this DDI or forced DWM onto the broken Blt redirect. */
        TG_GPU_ADAPTER *ad=(c&&c->Device&&c->Device->Engine)?(TG_GPU_ADAPTER *)c->Device->Engine:NULL;
        if(ad&&ad->Dock.Selected) {
            (VOID)InterlockedIncrement(&ad->Dock.PresentFlipPassExt);
            TgGpuRecordValue("PresentFlipPassExt",(long)ad->Dock.PresentFlipPassExt);
        }
        TgGpuRecordValue("PresentResult",(long)STATUS_SUCCESS);
        return STATUS_SUCCESS; /* Panel DDIs perform the scheduled MMIO flip. */
    }
    if(!c)return STATUS_INVALID_PARAMETER;
    const DXGK_PRESENTFLAGS blt={.Blt=1,.Rotate=1};
    if(!a->Flags.Blt || (a->Flags.Value&~blt.Value) || !c->Flags.VirtualAddressing ||
       !c->Device->Process)return STATUS_NOT_SUPPORTED;
    const BOOLEAN window = !c->Flags.GdiContext;
    if (window && (c->Flags.SystemContext || c->Device->Engine->PagingOnly || a->Flags.Rotate))
        return STATUS_NOT_SUPPORTED;
    if(!a->pAllocationInfo || !a->pDmaBuffer || !a->pDmaBufferPrivateData ||
       ((ULONG_PTR)a->pDmaBuffer&3) || !a->DmaBufferGpuVirtualAddress ||
       (a->SubRectCnt && !a->pDstSubRects))
        return STATUS_INVALID_PARAMETER;
    const UINT private_prefix = window ? sizeof(WINDOW_COPY_BUFFER) : sizeof(TG_GPU_QUEUE_ENTRY);
    if(a->DmaBufferPrivateDataSize<private_prefix)
        return STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;
    /* Virtual contexts use the 32-byte present records, not the legacy
     * 24-byte patch allocation list. See SHADOW_PRESENT.md for the checked
     * WDK layout and the installed Dxgkrnl producer. */
    const DXGK_PRESENTALLOCATIONINFO *src=&a->pAllocationInfo[DXGK_PRESENT_SOURCE_INDEX];
    const DXGK_PRESENTALLOCATIONINFO *dst=&a->pAllocationInfo[DXGK_PRESENT_DESTINATION_INDEX];
    TG_GPU_PRIMARY_ALLOCATION_REQUEST source,destination;
    NTSTATUS status=TgGpuGetPresentSurfaces(c->Device,src->hDeviceSpecificAllocation,
        dst->hDeviceSpecificAllocation,&source,&destination);
    if(!NT_SUCCESS(status))return status;
    /* The ordinary window path converts a typed RGBA backbuffer into the
     * runtime's XRGB staging surface. GDI rotations retain their existing
     * BGRA-only contract; no RGBA destination or scanout is admitted. */
    const BOOLEAN swap_red_blue=source.Format==D3DDDIFMT_A8B8G8R8;
    if(swap_red_blue && !window)return STATUS_NOT_SUPPORTED;
    if (window && (!(source.Buffer.flags & TG_GPU_ALLOCATION_LINEAR_SURFACE) ||
                   !(destination.Buffer.flags & TG_GPU_ALLOCATION_LINEAR_SURFACE) ||
                   destination.Format != D3DDDIFMT_X8R8G8B8 ||
                   source.Width != destination.Width || source.Height != destination.Height))
        return STATUS_NOT_SUPPORTED;
    UINT rotation=0;
    if(a->Flags.Rotate) {
        /* WDDM serializes the mode change against this source's presents.
         * Do not infer rotation merely from mismatching surface dimensions. */
        const TG_GPU_ADAPTER *adapter=(const TG_GPU_ADAPTER *)c->Device->Engine;
        switch(adapter->Panel.PathRotation) {
        case D3DKMDT_VPPR_IDENTITY: break;
        case D3DKMDT_VPPR_ROTATE90: rotation=90;break;
        case D3DKMDT_VPPR_ROTATE180: rotation=180;break;
        case D3DKMDT_VPPR_ROTATE270: rotation=270;break;
        default: return STATUS_NOT_SUPPORTED;
        }
    }
    /* 39.30: the GDI/window copy always targets the destination allocation the
     * OS supplied. 39.27-39.29 redirected it to Displayed.Address/MpoAddrLast,
     * which are DC scan PHYSICAL addresses on this GpuMmu driver, not GPU VAs.
     * That wrote into unrelated DWM address space and could never update the
     * scanout surface. Keep this path as a plain source->destination copy. */
    const UINT64 copy_dst_va=(UINT64)(ULONG_PTR)dst->AllocationVirtualAddress;
    const UINT dest_w=destination.Width,dest_h=destination.Height,dest_pitch=destination.Pitch;
    const D3DDDIFORMAT dest_format=destination.Format;
    {
        TG_GPU_ADAPTER *present_ad=(c->Device&&c->Device->Engine)?(TG_GPU_ADAPTER *)c->Device->Engine:NULL;
        if(present_ad) {
            present_ad->Dock.DstFormat=(LONG)destination.Format;
            present_ad->Dock.DisplayedFormat=(LONG)present_ad->Dock.Displayed.Format;
            present_ad->Dock.PresentDstAddr=(LONG)(ULONG_PTR)dst->AllocationVirtualAddress;
            present_ad->Dock.PresentSrcAddr=(LONG)(ULONG_PTR)src->AllocationVirtualAddress;
            present_ad->Dock.PresentDstPitch=(LONG)destination.Pitch;
            TgGpuRecordValue("PresentDstAddr",(long)dst->AllocationVirtualAddress);
            TgGpuRecordValue("PresentSrcAddr",(long)src->AllocationVirtualAddress);
            TgGpuRecordValue("PresentDstPitch",(long)destination.Pitch);
        }
    }
    struct tg_gpu_present_blit plan;
    if(!tg_gpu_present_blit_init(&plan,
        (struct tg_gpu_blit_surface){source.Width,source.Height,source.Pitch},
        (struct tg_gpu_blit_surface){dest_w,dest_h,dest_pitch},
        blit_rect(a->SrcRect),blit_rect(a->DstRect),rotation))
        return STATUS_INVALID_PARAMETER;
    if(src->PhysicalAdapterIndex || dst->PhysicalAdapterIndex ||
       !surface_va(c,src->AllocationVirtualAddress,source.Buffer.bytes) ||
       !surface_va(c,copy_dst_va,destination.Buffer.bytes))return STATUS_INVALID_PARAMETER;
    const BOOLEAN opaque=source.Format==D3DDDIFMT_X8R8G8B8 && dest_format==D3DDDIFMT_A8R8G8B8;
    const UINT packet_words=rotation==180?TG_GPU_PRESENT_HALFTURN_WORDS:((opaque||swap_red_blue)?17:13);
    /* Screen-to-screen overlap is not advertised. Shadow/primary ranges are
     * distinct; reject overlap before emitting any commands. */
    if(src->AllocationVirtualAddress<copy_dst_va+destination.Buffer.bytes &&
       copy_dst_va<src->AllocationVirtualAddress+source.Buffer.bytes)return STATUS_NOT_SUPPORTED;
    const UINT rectangles=a->SubRectCnt?a->SubRectCnt:1;
    UINT64 total=0;
    for(UINT i=0;i<rectangles;++i) {
        const RECT r=a->SubRectCnt?a->pDstSubRects[i]:a->DstRect;
        const UINT stripes=tg_gpu_present_blit_stripes(&plan,blit_rect(r));
        if(!stripes || total+stripes>UINT32_MAX)return STATUS_INVALID_PARAMETER;
        total+=stripes;
    }
    if(a->MultipassOffset>=total)return STATUS_INVALID_PARAMETER;
    UINT bytes=a->DmaSize<TG_GPU_COMMAND_CAPTURE_BYTES?a->DmaSize:TG_GPU_COMMAND_CAPTURE_BYTES;
    if (window && bytes > a->DmaBufferPrivateDataSize - private_prefix)
        bytes = a->DmaBufferPrivateDataSize - private_prefix;
    UINT *begin=a->pDmaBuffer,*p=begin,available=bytes/sizeof(UINT);
    UINT skip=a->MultipassOffset,next=a->MultipassOffset;
    for(UINT i=0;i<rectangles;++i) {
        const struct tg_gpu_blit_rect r=blit_rect(a->SubRectCnt?a->pDstSubRects[i]:a->DstRect);
        const UINT stripes=tg_gpu_present_blit_stripes(&plan,r);
        if(skip>=stripes){skip-=stripes;continue;}
        for(UINT stripe=skip;stripe<stripes;++stripe) {
            if(available<packet_words)goto encoded;
            UINT words;
            if(rotation==180) {
                struct tg_gpu_present_halfturn half;
                if(!tg_gpu_present_blit_halfturn(&plan,r,&half))return STATUS_INVALID_PARAMETER;
                words=tg_gpu_encode_present_halfturn(p,available,
                    src->AllocationVirtualAddress,copy_dst_va,&half,opaque!=FALSE);
            } else {
                struct tg_gpu_present_copy copy;
                if(!tg_gpu_present_blit_copy(&plan,r,stripe,&copy))return STATUS_INVALID_PARAMETER;
                words=tg_gpu_encode_present_copy(p,available,
                    src->AllocationVirtualAddress,copy_dst_va,&copy,opaque!=FALSE,window!=FALSE,
                    swap_red_blue!=FALSE);
            }
            if(!words)return STATUS_INVALID_PARAMETER;
            p+=words;available-=words;++next;
        }
        skip=0;
    }
encoded:
    if(p!=begin) {
        const UINT encoded_bytes = (UINT)((UCHAR *)p - (UCHAR *)begin);
        UCHAR *private_data = a->pDmaBufferPrivateData;
        UINT private_used = private_prefix;
        if (window) {
            WINDOW_COPY_BUFFER header = {WINDOW_COPY_MAGIC, encoded_bytes, a->DmaBufferGpuVirtualAddress};
            RtlCopyMemory(private_data, &header, sizeof(header));
            RtlCopyMemory(private_data + sizeof(header), begin, encoded_bytes);
            private_used += encoded_bytes;
        } else {
            PRESENT_BUFFER *gdi = (PRESENT_BUFFER *)private_data;
            RtlZeroMemory(gdi, sizeof(TG_GPU_QUEUE_ENTRY));
            *gdi = (PRESENT_BUFFER){PRESENT_MAGIC, encoded_bytes, c, begin, a->DmaBufferGpuVirtualAddress};
        }
        a->pDmaBuffer=p;
        a->pDmaBufferPrivateData=private_data+private_used;
        a->MultipassOffset=next;
    }
    NTSTATUS result=next==total?STATUS_SUCCESS:STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;
    {
        TG_GPU_ADAPTER *ad=(c->Device&&c->Device->Engine)?(TG_GPU_ADAPTER *)c->Device->Engine:NULL;
        if(ad) {
            ad->Dock.PresentCopySrc=(LONG)(ULONG_PTR)src->AllocationVirtualAddress;
            ad->Dock.PresentCopyDst=(LONG)(ULONG)copy_dst_va;
            ad->Dock.PresentCopyPitch=(LONG)dest_pitch;
            ad->Dock.PresentCopyFormat=(LONG)dest_format;
            ad->Dock.PresentCopyStatus=(LONG)result;
            TgGpuRecordValue("PresentCopySrc",(long)src->AllocationVirtualAddress);
            TgGpuRecordValue("PresentCopyDst",(long)copy_dst_va);
            TgGpuRecordValue("PresentCopyPitch",(long)dest_pitch);
            TgGpuRecordValue("PresentCopyFormat",(long)dest_format);
            TgGpuRecordValue("PresentCopyStatus",(long)result);
        }
    }
    return result;
}

NTSTATUS TgGpuCapturePresentSnapshot(TG_GPU_CONTEXT_ENGINE *e,
    const DXGKARG_SUBMITCOMMANDVIRTUAL *a,TG_GPU_COMMAND_SNAPSHOT **out)
{
    TG_GPU_CONTEXT_WORK work={0};
    PAGED_CODE();
    if(!out)return STATUS_INVALID_PARAMETER;
    *out=NULL;
    if(!a || a->DmaBufferUmdPrivateDataSize>a->DmaBufferPrivateDataSize || !a->pDmaBufferPrivateData ||
       a->DmaBufferSize>TG_GPU_COMMAND_CAPTURE_BYTES)return STATUS_INVALID_PARAMETER;
    /* Only a registered GDI context owns the pointer-bearing GDI record. */
    NTSTATUS status=TgGpuCaptureContextWork(e,a,NULL,&work);
    if(!NT_SUCCESS(status))return status;
    const VOID *commands = NULL;
    if (work.Context->Flags.GdiContext && a->DmaBufferPrivateDataSize == sizeof(TG_GPU_QUEUE_ENTRY)) {
        const PRESENT_BUFFER *gdi = a->pDmaBufferPrivateData;
        if (gdi->Magic == PRESENT_MAGIC && gdi->Context == work.Context &&
            gdi->GpuAddress == a->DmaBufferVirtualAddress && gdi->Bytes == a->DmaBufferSize)
            commands = gdi->CpuAddress;
    } else if (!work.Context->Flags.GdiContext && !work.Context->Flags.SystemContext &&
               !e->PagingOnly && a->Flags.Present &&
               a->DmaBufferPrivateDataSize >= sizeof(WINDOW_COPY_BUFFER) + a->DmaBufferSize) {
        WINDOW_COPY_BUFFER header;
        RtlCopyMemory(&header, a->pDmaBufferPrivateData, sizeof(header));
        if (header.Magic == WINDOW_COPY_MAGIC && header.Bytes == a->DmaBufferSize &&
            header.GpuAddress == a->DmaBufferVirtualAddress)
            commands = (const UCHAR *)a->pDmaBufferPrivateData + sizeof(header);
    }
    if (!commands) status = STATUS_INVALID_PARAMETER;
    else {
        TG_GPU_COMMAND_SNAPSHOT *s=ExAllocatePool2(POOL_FLAG_NON_PAGED,sizeof(*s)+a->DmaBufferSize,SNAPSHOT_TAG);
        if(!s)status=STATUS_NO_MEMORY;
        else {
            const struct tg_gpu_command_va va={
                work.Root.VaLimit,work.InternalVa,work.InternalVa+TG_GPU_INTERNAL_COVERAGE
            };
            s->Bytes=a->DmaBufferSize;
            RtlCopyMemory(s->Words,commands,s->Bytes);
            if (!tg_gpu_prepare_command_stream(s->Words,s->Bytes,&va,&s->Info)) {
                TgGpuFreeCommandSnapshot(s);
                status=STATUS_INVALID_PARAMETER;
            } else {
                *out=s;
            }
        }
    }
    (VOID)TgGpuCancelCapturedWork(e,&work);
    return status;
}
