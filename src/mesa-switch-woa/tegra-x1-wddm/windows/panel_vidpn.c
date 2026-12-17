/* SPDX-License-Identifier: MIT */
#include "adapter.h"
#include "diagnostic_events.h"
extern void TgGpuRecordValue(const char *,long);

typedef struct _PANEL_PATH {
    const DXGK_VIDPN_INTERFACE *VidPn;
    const DXGK_VIDPNTOPOLOGY_INTERFACE *Topology;
    D3DKMDT_HVIDPNTOPOLOGY Handle;
    const D3DKMDT_VIDPN_PRESENT_PATH *Path;
} PANEL_PATH;

enum panel_mode_state {
    PanelModeUnpinned, PanelModeNative, PanelModeUnsupported, DockMode720, DockMode1080
};
static ULONG dock_mode(enum panel_mode_state mode)
{return mode==DockMode720?TG_DP_720P60:mode==DockMode1080?TG_DP_1080P60:0;}
static enum panel_mode_state dock_state(ULONG mode)
{return mode==TG_DP_720P60?DockMode720:mode==TG_DP_1080P60?DockMode1080:PanelModeUnsupported;}

/* The WDK exposes DXGK_CONNECTION_STATUS values only to C++ sources. */
enum { TgGpuLinkConfigurationSucceeded = 14 };
static volatile LONG64 timing_change_id;

/* The firmware drives the panel over a fixed RGB888 DSI link. */
static const D3DKMDT_WIRE_FORMAT_AND_PREFERENCE panel_wire_format = {
    .Rgb = D3DKMDT_BITS_PER_COMPONENT_08,
};

static NTSTATUS acquire_path(TG_GPU_ADAPTER *adapter, D3DKMDT_HVIDPN vidpn, PANEL_PATH *path)
{
    if (!vidpn)
        return STATUS_SUCCESS;
    const DXGKRNL_INTERFACE *dxgk = &adapter->Engine.Dxgk;
    if (!dxgk->DxgkCbQueryVidPnInterface)
        return STATUS_DEVICE_NOT_READY;
    NTSTATUS status = dxgk->DxgkCbQueryVidPnInterface(vidpn,
        DXGK_VIDPN_INTERFACE_VERSION_V1, &path->VidPn);
    if (!NT_SUCCESS(status))
        return status;
    status = path->VidPn->pfnGetTopology(vidpn, &path->Handle, &path->Topology);
    if (!NT_SUCCESS(status))
        return status;
    SIZE_T count = 0;
    status = path->Topology->pfnGetNumPaths(path->Handle, &count);
    if (!NT_SUCCESS(status) || count == 0)
        return status;
    if (count != 1)
        return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    return path->Topology->pfnAcquireFirstPathInfo(path->Handle, &path->Path);
}

/* Find one path by target in a (possibly multi-path) functional VidPn.
 * Unlike acquire_path(), this does not require the topology to have exactly one
 * path: SetTimingsFromVidPn legitimately carries inactive paths too. */
static NTSTATUS acquire_target_path(TG_GPU_ADAPTER *adapter, D3DKMDT_HVIDPN vidpn,
    D3DDDI_VIDEO_PRESENT_TARGET_ID target, PANEL_PATH *path, BOOLEAN *found)
{
    *found = FALSE;
    if (!vidpn)
        return STATUS_SUCCESS;
    const DXGKRNL_INTERFACE *dxgk = &adapter->Engine.Dxgk;
    if (!dxgk->DxgkCbQueryVidPnInterface)
        return STATUS_DEVICE_NOT_READY;
    NTSTATUS status = dxgk->DxgkCbQueryVidPnInterface(vidpn,
        DXGK_VIDPN_INTERFACE_VERSION_V1, &path->VidPn);
    if (!NT_SUCCESS(status))
        return status;
    status = path->VidPn->pfnGetTopology(vidpn, &path->Handle, &path->Topology);
    if (!NT_SUCCESS(status))
        return status;
    SIZE_T count = 0;
    status = path->Topology->pfnGetNumPaths(path->Handle, &count);
    if (!NT_SUCCESS(status))
        return status;
    const D3DKMDT_VIDPN_PRESENT_PATH *current = NULL;
    status = path->Topology->pfnAcquireFirstPathInfo(path->Handle, &current);
    while (NT_SUCCESS(status) && current) {
        if (current->VidPnTargetId == target) {
            path->Path = current;
            *found = TRUE;
            return STATUS_SUCCESS;
        }
        const D3DKMDT_VIDPN_PRESENT_PATH *next = NULL;
        status = path->Topology->pfnAcquireNextPathInfo(path->Handle, current, &next);
        (VOID)path->Topology->pfnReleasePathInfo(path->Handle, current);
        current = next;
    }
    return NT_SUCCESS(status) ? STATUS_SUCCESS : status;
}

static bool supported_path(const TG_GPU_ADAPTER *adapter, const D3DKMDT_VIDPN_PRESENT_PATH *path)
{
    const D3DKMDT_VIDPN_PRESENT_PATH_TRANSFORMATION *x = &path->ContentTransformation;
    const BOOLEAN external=TgGpuDockTarget(adapter,path->VidPnTargetId);
    return path->VidPnSourceId == 0 && (path->VidPnTargetId == adapter->Panel.Boot.TargetId || external) &&
        (x->Scaling == D3DKMDT_VPPS_IDENTITY || x->Scaling == D3DKMDT_VPPS_UNPINNED ||
         x->Scaling == D3DKMDT_VPPS_NOTSPECIFIED || x->Scaling == D3DKMDT_VPPS_UNINITIALIZED) &&
        ((x->Rotation >= D3DKMDT_VPPR_IDENTITY &&
          x->Rotation <= (external?D3DKMDT_VPPR_IDENTITY:D3DKMDT_VPPR_ROTATE270)) ||
         x->Rotation == D3DKMDT_VPPR_UNPINNED ||
         x->Rotation == D3DKMDT_VPPR_NOTSPECIFIED || x->Rotation == D3DKMDT_VPPR_UNINITIALIZED);
}

static D3DKMDT_VIDPN_PRESENT_PATH_ROTATION path_rotation(const D3DKMDT_VIDPN_PRESENT_PATH *path)
{
    const D3DKMDT_VIDPN_PRESENT_PATH_ROTATION rotation=path->ContentTransformation.Rotation;
    return rotation>=D3DKMDT_VPPR_IDENTITY && rotation<=D3DKMDT_VPPR_ROTATE270 ?
        rotation : D3DKMDT_VPPR_IDENTITY;
}

static bool same_size(D3DKMDT_2DREGION a, D3DKMDT_2DREGION b)
{
    return a.cx == b.cx && a.cy == b.cy;
}

static bool fixed_rotation(D3DKMDT_VIDPN_PRESENT_PATH_ROTATION rotation)
{
    return rotation >= D3DKMDT_VPPR_IDENTITY && rotation <= D3DKMDT_VPPR_ROTATE270;
}

static enum panel_mode_state source_layout(const D3DKMDT_VIDPN_SOURCE_MODE *mode,BOOLEAN external)
{
    /* VidPN mode enumeration describes the unrotated source surface. CCD's
     * rotated desktop extent is not a second monitor/source mode. Requiring
     * a landscape source for quarter turns removes 90/270 from the OS mode
     * list. A DXGI primary independently supplies its actual storage layout
     * to allocation.c and panel_scanout.c; do not change that allocation here. */
    const D3DKMDT_GRAPHICS_RENDERING_FORMAT *g = &mode->Format.Graphics;
    if (mode->Type != D3DKMDT_RMT_GRAPHICS ||
        !same_size(g->PrimSurfSize, g->VisibleRegionSize) ||
        (g->PixelFormat != D3DDDIFMT_X8R8G8B8 && g->PixelFormat != D3DDDIFMT_A8R8G8B8) ||
        g->PixelValueAccessMode != D3DKMDT_PVAM_DIRECT)
        return PanelModeUnsupported;
    if(external) {
        for(ULONG id=1;id<=2;++id) {
            const struct tg_dp_mode *m=tg_dp_mode(id);
            if(g->PrimSurfSize.cx==m->width&&g->PrimSurfSize.cy==m->height&&g->Stride==m->width*4)
                return dock_state(id);
        }
        return PanelModeUnsupported;
    }
    if (g->PrimSurfSize.cx == T214_DC_PANEL_WIDTH && g->PrimSurfSize.cy == T214_DC_PANEL_HEIGHT &&
        g->Stride == T214_DC_PANEL_PITCH)
        return PanelModeNative;
    return PanelModeUnsupported;
}

static bool is_native_target(const D3DKMDT_VIDEO_SIGNAL_INFO *signal)
{
    return same_size(signal->ActiveSize, TgGpuPanelSignal.ActiveSize) &&
        same_size(signal->TotalSize, TgGpuPanelSignal.TotalSize) &&
        signal->PixelRate == TgGpuPanelSignal.PixelRate &&
        signal->VSyncFreq.Denominator != 0 &&
        signal->VSyncFreq.Numerator == 60ull * signal->VSyncFreq.Denominator &&
        signal->AdditionalSignalInfo.ScanLineOrdering == D3DDDI_VSSLO_PROGRESSIVE;
}

static NTSTATUS pinned_source(const DXGK_VIDPN_INTERFACE *api, D3DKMDT_HVIDPN vidpn,
    BOOLEAN external,enum panel_mode_state *state)
{
    const DXGK_VIDPNSOURCEMODESET_INTERFACE *modes;
    D3DKMDT_HVIDPNSOURCEMODESET set;
    NTSTATUS status = api->pfnAcquireSourceModeSet(vidpn, 0, &set, &modes);
    if (!NT_SUCCESS(status))
        return status;
    const D3DKMDT_VIDPN_SOURCE_MODE *mode = NULL;
    status = modes->pfnAcquirePinnedModeInfo(set, &mode);
    if (status == STATUS_GRAPHICS_MODE_NOT_PINNED || (NT_SUCCESS(status) && !mode)) {
        *state = PanelModeUnpinned;
        status = STATUS_SUCCESS;
    } else if (NT_SUCCESS(status)) {
        *state = source_layout(mode,external);
        status = modes->pfnReleaseModeInfo(set, mode);
    }
    NTSTATUS release = api->pfnReleaseSourceModeSet(vidpn, set);
    return NT_SUCCESS(status) ? release : status;
}

static NTSTATUS pinned_target(const DXGK_VIDPN_INTERFACE *api, D3DKMDT_HVIDPN vidpn,
    D3DDDI_VIDEO_PRESENT_TARGET_ID target, BOOLEAN external,enum panel_mode_state *state)
{
    const DXGK_VIDPNTARGETMODESET_INTERFACE *modes;
    D3DKMDT_HVIDPNTARGETMODESET set;
    NTSTATUS status = api->pfnAcquireTargetModeSet(vidpn, target, &set, &modes);
    if (!NT_SUCCESS(status))
        return status;
    const D3DKMDT_VIDPN_TARGET_MODE *mode = NULL;
    status = modes->pfnAcquirePinnedModeInfo(set, &mode);
    if (status == STATUS_GRAPHICS_MODE_NOT_PINNED || (NT_SUCCESS(status) && !mode)) {
        *state = PanelModeUnpinned;
        status = STATUS_SUCCESS;
    } else if (NT_SUCCESS(status)) {
        *state = external?dock_state(TgGpuDockSignalMode(&mode->VideoSignalInfo)):
            is_native_target(&mode->VideoSignalInfo) ? PanelModeNative : PanelModeUnsupported;
        status = modes->pfnReleaseModeInfo(set, mode);
    }
    NTSTATUS release = api->pfnReleaseTargetModeSet(vidpn, set);
    return NT_SUCCESS(status) ? release : status;
}

static NTSTATUS add_source(const DXGK_VIDPN_INTERFACE *api, D3DKMDT_HVIDPN vidpn,
    D3DDDIFORMAT format,ULONG mask)
{
    const DXGK_VIDPNSOURCEMODESET_INTERFACE *modes;
    D3DKMDT_HVIDPNSOURCEMODESET set;
    NTSTATUS status = api->pfnCreateNewSourceModeSet(vidpn, 0, &set, &modes);
    if (!NT_SUCCESS(status))
        return status;
    /* CDD enumerates A8R8G8B8 for a 32-bit GDI desktop. The firmware may
     * hand over X8R8G8B8, which the panel can scan with the same pitch. */
    const D3DDDIFORMAT formats[] = {format, D3DDDIFMT_A8R8G8B8};
    const UINT count = format == D3DDDIFMT_A8R8G8B8 ? 1 : 2;
    for (UINT selection=0;selection<=2&&NT_SUCCESS(status);++selection) {
      if(mask?!(mask&selection)||!selection:selection!=0)continue;
      D3DKMDT_VIDEO_SIGNAL_INFO signal=TgGpuPanelSignal;
      if(selection)TgGpuDockSignal(selection,&signal);
      for (UINT i = 0; i < count; ++i) {
        D3DKMDT_VIDPN_SOURCE_MODE *mode;
        status = modes->pfnCreateNewModeInfo(set, &mode);
        if (!NT_SUCCESS(status))
            break;
        mode->Type = D3DKMDT_RMT_GRAPHICS;
        mode->Format.Graphics = (D3DKMDT_GRAPHICS_RENDERING_FORMAT){
            .PrimSurfSize = signal.ActiveSize,
            .VisibleRegionSize = signal.ActiveSize,
            .Stride = signal.ActiveSize.cx*4,
            .PixelFormat = formats[i],
            .ColorBasis = D3DKMDT_CB_SRGB,
            .PixelValueAccessMode = D3DKMDT_PVAM_DIRECT,
        };
        status = modes->pfnAddMode(set, mode);
        if (!NT_SUCCESS(status)) {
            (VOID)modes->pfnReleaseModeInfo(set, mode);
            break;
        }
      }
    }
    if (NT_SUCCESS(status)) {
        status = api->pfnAssignSourceModeSet(vidpn, 0, set);
        /* Assign consumes the set only on success; release on every failure. */
        if (NT_SUCCESS(status))
            return status;
    }
    (VOID)api->pfnReleaseSourceModeSet(vidpn, set);
    return status;
}

static NTSTATUS add_target(const DXGK_VIDPN_INTERFACE *api, D3DKMDT_HVIDPN vidpn,
    D3DDDI_VIDEO_PRESENT_TARGET_ID target,ULONG mask)
{
    const DXGK_VIDPNTARGETMODESET_INTERFACE *modes;
    D3DKMDT_HVIDPNTARGETMODESET set;
    NTSTATUS status = api->pfnCreateNewTargetModeSet(vidpn, target, &set, &modes);
    if (!NT_SUCCESS(status))
        return status;
    for(ULONG id=0;id<=2&&NT_SUCCESS(status);++id) {
      if(mask?!(mask&id)||!id:id!=0)continue;
      D3DKMDT_VIDPN_TARGET_MODE *mode;
      status = modes->pfnCreateNewModeInfo(set, &mode);
      if (NT_SUCCESS(status)) {
        mode->VideoSignalInfo = TgGpuPanelSignal;
        if(id)TgGpuDockSignal(id,&mode->VideoSignalInfo);
        mode->WireFormatAndPreference = panel_wire_format;
        mode->Preference=!id||id==(mask&2?2u:1u)?D3DKMDT_MP_PREFERRED:D3DKMDT_MP_NOTPREFERRED;
        status = modes->pfnAddMode(set, mode);
        if (!NT_SUCCESS(status))
            (VOID)modes->pfnReleaseModeInfo(set, mode);
      }
    }
    if (NT_SUCCESS(status)) {
        status = api->pfnAssignTargetModeSet(vidpn, target, set);
        /* Assign consumes the set only on success; release on every failure. */
        if (NT_SUCCESS(status))
            return status;
    }
    (VOID)api->pfnReleaseTargetModeSet(vidpn, set);
    return status;
}

/* Recommendation-mode mode sets: one preferred mode, explicitly pinned.
 * D3DKMDT_VIDPN_*_MODE::Id is assigned at pfnCreateNewModeInfo time; pfnAddMode
 * consumes the mode info on success, so the ID is saved before adding and then
 * used with pfnPinMode. */
static NTSTATUS add_pinned_source(const DXGK_VIDPN_INTERFACE *api, D3DKMDT_HVIDPN vidpn,
    ULONG mask)
{
    const DXGK_VIDPNSOURCEMODESET_INTERFACE *modes;
    D3DKMDT_HVIDPNSOURCEMODESET set;
    D3DKMDT_VIDPN_SOURCE_MODE *mode;
    NTSTATUS status = api->pfnCreateNewSourceModeSet(vidpn, 0, &set, &modes);
    if (!NT_SUCCESS(status))
        return status;
    status = modes->pfnCreateNewModeInfo(set, &mode);
    if (!NT_SUCCESS(status)) {
        (VOID)api->pfnReleaseSourceModeSet(vidpn, set);
        return status;
    }
    const ULONG selection = (mask & 2) ? 2 : (mask & 1) ? 1 : 0;
    D3DKMDT_VIDEO_SIGNAL_INFO signal = TgGpuPanelSignal;
    if (selection)
        TgGpuDockSignal(selection, &signal);
    mode->Type = D3DKMDT_RMT_GRAPHICS;
    mode->Format.Graphics = (D3DKMDT_GRAPHICS_RENDERING_FORMAT){
        .PrimSurfSize = signal.ActiveSize,
        .VisibleRegionSize = signal.ActiveSize,
        .Stride = signal.ActiveSize.cx * 4,
        .PixelFormat = D3DDDIFMT_A8R8G8B8,
        .ColorBasis = D3DKMDT_CB_SRGB,
        .PixelValueAccessMode = D3DKMDT_PVAM_DIRECT,
    };
    const D3DKMDT_VIDEO_PRESENT_SOURCE_MODE_ID id = mode->Id;
    status = modes->pfnAddMode(set, mode);
    if (!NT_SUCCESS(status)) {
        (VOID)modes->pfnReleaseModeInfo(set, mode);
        (VOID)api->pfnReleaseSourceModeSet(vidpn, set);
        return status;
    }
    status = modes->pfnPinMode(set, id);
    if (NT_SUCCESS(status))
        status = api->pfnAssignSourceModeSet(vidpn, 0, set);
    if (NT_SUCCESS(status))
        return status;
    (VOID)api->pfnReleaseSourceModeSet(vidpn, set);
    return status;
}

static NTSTATUS add_pinned_target(const DXGK_VIDPN_INTERFACE *api, D3DKMDT_HVIDPN vidpn,
    D3DDDI_VIDEO_PRESENT_TARGET_ID target, ULONG mask)
{
    const DXGK_VIDPNTARGETMODESET_INTERFACE *modes;
    D3DKMDT_HVIDPNTARGETMODESET set;
    D3DKMDT_VIDPN_TARGET_MODE *mode;
    NTSTATUS status = api->pfnCreateNewTargetModeSet(vidpn, target, &set, &modes);
    if (!NT_SUCCESS(status))
        return status;
    status = modes->pfnCreateNewModeInfo(set, &mode);
    if (!NT_SUCCESS(status)) {
        (VOID)api->pfnReleaseTargetModeSet(vidpn, set);
        return status;
    }
    const ULONG selection = (mask & 2) ? 2 : (mask & 1) ? 1 : 0;
    mode->VideoSignalInfo = TgGpuPanelSignal;
    if (selection)
        TgGpuDockSignal(selection, &mode->VideoSignalInfo);
    mode->WireFormatAndPreference = panel_wire_format;
    mode->Preference = D3DKMDT_MP_PREFERRED;
    const D3DKMDT_VIDEO_PRESENT_TARGET_MODE_ID id = mode->Id;
    status = modes->pfnAddMode(set, mode);
    if (!NT_SUCCESS(status)) {
        (VOID)modes->pfnReleaseModeInfo(set, mode);
        (VOID)api->pfnReleaseTargetModeSet(vidpn, set);
        return status;
    }
    status = modes->pfnPinMode(set, id);
    if (NT_SUCCESS(status))
        status = api->pfnAssignTargetModeSet(vidpn, target, set);
    if (NT_SUCCESS(status))
        return status;
    (VOID)api->pfnReleaseTargetModeSet(vidpn, set);
    return status;
}

static NTSTATUS APIENTRY is_supported(HANDLE context, DXGKARG_ISSUPPORTEDVIDPN *args)
{
    TG_GPU_ADAPTER *adapter = context;
    PAGED_CODE();
    if (!adapter || !args)
        return STATUS_INVALID_PARAMETER;
    TgGpuRecordValue("IsSupVidPn", 1);
    args->IsVidPnSupported = FALSE;
    if (!adapter->Panel.Dc.owned)
        return STATUS_DEVICE_NOT_READY;
    PANEL_PATH path = {0};
    NTSTATUS status = acquire_path(adapter, args->hDesiredVidPn, &path);
    if (status == STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY)
        return STATUS_SUCCESS;
    if (!NT_SUCCESS(status))
        return status;
    if (!path.Path) {
        args->IsVidPnSupported = TRUE; /* No output is a valid topology. */
        return STATUS_SUCCESS;
    }

    if (supported_path(adapter, path.Path)) {
        enum panel_mode_state source, target;
        BOOLEAN external=TgGpuDockTarget(adapter,path.Path->VidPnTargetId);
        status = pinned_source(path.VidPn, args->hDesiredVidPn, external,&source);
        if (NT_SUCCESS(status))
            status = pinned_target(path.VidPn, args->hDesiredVidPn, path.Path->VidPnTargetId, external,&target);
        if (NT_SUCCESS(status))
            args->IsVidPnSupported = source != PanelModeUnsupported &&
                target != PanelModeUnsupported &&
                (source==PanelModeUnpinned||target==PanelModeUnpinned||source==target) &&
                (!external||((source==PanelModeUnpinned||(TgGpuDockModes(adapter)&dock_mode(source)))&&
                             (target==PanelModeUnpinned||(TgGpuDockModes(adapter)&dock_mode(target)))&&TgGpuDockModes(adapter)));
    }
    NTSTATUS release = path.Topology->pfnReleasePathInfo(path.Handle, path.Path);
    return NT_SUCCESS(status) ? release : status;
}

static NTSTATUS APIENTRY query_hardware_capability(HANDLE context, DXGKARG_QUERYVIDPNHWCAPABILITY *args)
{
    const TG_GPU_ADAPTER *adapter = context;
    PAGED_CODE();
    if (!adapter || !args || !args->hFunctionalVidPn)
        return STATUS_INVALID_PARAMETER;
    if (!adapter->Panel.Dc.owned)
        return STATUS_DEVICE_NOT_READY;
    if (args->SourceId != 0)
        return STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_SOURCE;
    if (args->TargetId != adapter->Panel.Boot.TargetId && !TgGpuDockTarget(adapter,args->TargetId))
        return STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_TARGET;
    /* Full-panel primary rotation is performed by Window A fetch hardware.
     * Explicit Rotate Blts and panel-oriented shared primaries remain valid. */
    args->VidPnHWCaps = (D3DKMDT_VIDPN_HW_CAPABILITY){0};
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY enumerate_modes(HANDLE context, const DXGKARG_ENUMVIDPNCOFUNCMODALITY *args)
{
    TG_GPU_ADAPTER *adapter = context;
    PAGED_CODE();
    if (!adapter || !args)
        return STATUS_INVALID_PARAMETER;
    TgGpuRecordValue("EnumCofunc", 1);
    if (!adapter->Panel.Dc.owned)
        return STATUS_DEVICE_NOT_READY;
    D3DKMDT_HVIDPN vidpn = args->hConstrainingVidPn;
    PANEL_PATH path = {0};
    NTSTATUS status = acquire_path(adapter, vidpn, &path);
    if (!NT_SUCCESS(status) || !path.Path)
        return status;
    D3DDDI_VIDEO_PRESENT_TARGET_ID target = path.Path->VidPnTargetId;
    if (!supported_path(adapter, path.Path)) {
        status = STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
        goto done;
    }

    enum panel_mode_state source_mode, target_mode;
    BOOLEAN external=TgGpuDockTarget(adapter,target);
    status = pinned_source(path.VidPn, vidpn, external,&source_mode);
    if (NT_SUCCESS(status))
        status = pinned_target(path.VidPn, vidpn, target, external,&target_mode);
    if (!NT_SUCCESS(status))
        goto done;
    const D3DKMDT_VIDPN_PRESENT_PATH_ROTATION rotation = path.Path->ContentTransformation.Rotation;
    if (source_mode == PanelModeUnsupported || target_mode == PanelModeUnsupported) {
        status = STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
        goto done;
    }
    ULONG mask=external?TgGpuDockModes(adapter):0;
    if(external) {
        if(source_mode!=PanelModeUnpinned)mask&=dock_mode(source_mode);
        if(target_mode!=PanelModeUnpinned)mask&=dock_mode(target_mode);
        if(!mask){status=STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;goto done;}
    }

    const bool source_pivot = args->EnumPivotType == D3DKMDT_EPT_VIDPNSOURCE &&
        args->EnumPivot.VidPnSourceId == 0;
    const bool target_pivot = args->EnumPivotType == D3DKMDT_EPT_VIDPNTARGET &&
        args->EnumPivot.VidPnTargetId == target;
    if (source_mode == PanelModeUnpinned && !source_pivot)
        status = add_source(path.VidPn, vidpn, adapter->Panel.Boot.ColorFormat,mask);
    if (NT_SUCCESS(status) && target_mode == PanelModeUnpinned && !target_pivot)
        status = add_target(path.VidPn, vidpn, target,mask);
    if (!NT_SUCCESS(status))
        goto done;

    D3DKMDT_VIDPN_PRESENT_PATH update = *path.Path;
    const bool path_pivot = (args->EnumPivotType == D3DKMDT_EPT_SCALING ||
        args->EnumPivotType == D3DKMDT_EPT_ROTATION) &&
        args->EnumPivot.VidPnSourceId == 0 && args->EnumPivot.VidPnTargetId == target;
    if (args->EnumPivotType != D3DKMDT_EPT_SCALING || !path_pivot)
        update.ContentTransformation.ScalingSupport =
            (D3DKMDT_VIDPN_PRESENT_PATH_SCALING_SUPPORT){.Identity = 1};
    if (!fixed_rotation(rotation) &&
        (args->EnumPivotType != D3DKMDT_EPT_ROTATION || !path_pivot)) {
        update.ContentTransformation.RotationSupport =
            (D3DKMDT_VIDPN_PRESENT_PATH_ROTATION_SUPPORT){.Identity = 1,
                .Rotate90 = !external, .Rotate180 = !external, .Rotate270 = !external, .Offset0 = 1};
    }
    status = path.Topology->pfnUpdatePathSupportInfo(path.Handle, &update);
done:
    {
        NTSTATUS release = path.Topology->pfnReleasePathInfo(path.Handle, path.Path);
        return NT_SUCCESS(status) ? release : status;
    }
}

static NTSTATUS validate_commit(TG_GPU_ADAPTER *adapter, D3DKMDT_HVIDPN vidpn,
    bool inherited, bool *attached, D3DKMDT_VIDPN_PRESENT_PATH_ROTATION *rotation,
    ULONG *target_uid,ULONG *mode_id)
{
    PANEL_PATH path = {0};
    NTSTATUS status = acquire_path(adapter, vidpn, &path);
    if (!NT_SUCCESS(status))
        return status;
    *attached = path.Path != NULL;
    *mode_id=0;
    *target_uid=*attached?path.Path->VidPnTargetId:
        adapter->Dock.Selected?adapter->Dock.Target:adapter->Panel.Boot.TargetId;
    if (rotation)
        *rotation = *attached ? path_rotation(path.Path) : D3DKMDT_VPPR_IDENTITY;
    if (!*attached)
        return STATUS_SUCCESS;

    if (!supported_path(adapter, path.Path)) {
        status = STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    } else {
        enum panel_mode_state source, target;
        BOOLEAN external=TgGpuDockTarget(adapter,*target_uid);
        status = pinned_source(path.VidPn, vidpn, external,&source);
        if (NT_SUCCESS(status))
            status = pinned_target(path.VidPn, vidpn, path.Path->VidPnTargetId, external,&target);
        if (NT_SUCCESS(status) && (source == PanelModeUnsupported ||
            target == PanelModeUnsupported ||
            (source!=PanelModeUnpinned&&target!=PanelModeUnpinned&&source!=target) ||
            ((!inherited||external) && (source == PanelModeUnpinned || target == PanelModeUnpinned)) ||
            (external&&!(TgGpuDockModes(adapter)&dock_mode(target)))))
            status = STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
        if(NT_SUCCESS(status)&&external)*mode_id=dock_mode(target);
    }
    NTSTATUS release = path.Topology->pfnReleasePathInfo(path.Handle, path.Path);
    return NT_SUCCESS(status) ? release : status;
}

/* Validate the path for one target in a possibly multi-path VidPn, using the
 * same rules as validate_commit() but without requiring a single-path
 * topology. Returns attached=false when that target has no path. */
static NTSTATUS validate_target_path(TG_GPU_ADAPTER *adapter, D3DKMDT_HVIDPN vidpn,
    D3DDDI_VIDEO_PRESENT_TARGET_ID target, bool inherited, bool *attached,
    D3DKMDT_VIDPN_PRESENT_PATH_ROTATION *rotation, ULONG *mode_id)
{
    PANEL_PATH path = {0};
    BOOLEAN found = FALSE;
    *attached = false;
    *mode_id = 0;
    *rotation = D3DKMDT_VPPR_IDENTITY;
    if (!adapter)
        return STATUS_INVALID_PARAMETER;
    NTSTATUS status = acquire_target_path(adapter, vidpn, target, &path, &found);
    if (!NT_SUCCESS(status))
        return status;
    if (!found)
        return STATUS_SUCCESS;
    *attached = true;
    if (!supported_path(adapter, path.Path)) {
        status = STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    } else {
        enum panel_mode_state source, target_mode;
        BOOLEAN external = TgGpuDockTarget(adapter, target);
        status = pinned_source(path.VidPn, vidpn, external, &source);
        if (NT_SUCCESS(status))
            status = pinned_target(path.VidPn, vidpn, target, external, &target_mode);
        if (NT_SUCCESS(status) && (source == PanelModeUnsupported ||
            target_mode == PanelModeUnsupported ||
            (source != PanelModeUnpinned && target_mode != PanelModeUnpinned && source != target_mode) ||
            ((!inherited || external) && (source == PanelModeUnpinned || target_mode == PanelModeUnpinned)) ||
            (external && !(TgGpuDockModes(adapter) & dock_mode(target_mode)))))
            status = STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
        if (NT_SUCCESS(status)) {
            *rotation = path_rotation(path.Path);
            if (external)
                *mode_id = dock_mode(target_mode);
        }
    }
    NTSTATUS release = path.Topology->pfnReleasePathInfo(path.Handle, path.Path);
    return NT_SUCCESS(status) ? release : status;
}

static NTSTATUS APIENTRY recommend_functional(HANDLE context,
    const DXGKARG_RECOMMENDFUNCTIONALVIDPN *args)
{
    TG_GPU_ADAPTER *adapter = context;
    D3DKMDT_HVIDPN vidpn;
    const DXGKRNL_INTERFACE *dxgk;
    const DXGK_VIDPN_INTERFACE *api = NULL;
    D3DKMDT_HVIDPNTOPOLOGY topo = NULL;
    const DXGK_VIDPNTOPOLOGY_INTERFACE *topoApi = NULL;
    D3DKMDT_VIDPN_PRESENT_PATH *path = NULL;
    ULONG target, mask;
    NTSTATUS s;
    PAGED_CODE();
    if (!adapter || !args || !args->hRecommendedFunctionalVidPn)
        return STATUS_INVALID_PARAMETER;

    /* F2: only a real user/hotkey request while docked may recommend the dock.
     * FIRMWARE means "describe the inherited state"; UNINITIALIZED and the
     * undocked case keep build37's known-good NO_RECOMMENDED answer. */
    TgGpuRecordValue("DockRecFvp", 0);
    TgGpuRecordValue("DockRecFvpReason", (long)args->RequestReason);
    mask = TgGpuDockModes(adapter);
    ULONG dock_target = adapter->Dock.Target;
    BOOLEAN dock = (mask != 0) && TgGpuDockTarget(adapter, dock_target);
    TgGpuRecordValue("DockRecFvpDock", dock ? 1 : 0);
    TgGpuRecordValue("DockRecFvpTarget", (long)(dock ? dock_target : adapter->Panel.Boot.TargetId));
    TgGpuRecordValue("DockRecFvpMask", (long)mask);
    if (!adapter->Panel.Dc.owned) {
        TgGpuRecordValue("DockRecFvpStatus", (long)STATUS_DEVICE_NOT_READY);
        return STATUS_DEVICE_NOT_READY;
    }
    if (!dock || (args->RequestReason != DXGK_RFVR_HOTKEY &&
                  args->RequestReason != DXGK_RFVR_USERMODE)) {
        TgGpuRecordValue("DockRecFvpStatus", (long)STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN);
        return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN;
    }

    /* F3: a functional VidPn is one with a path and pinned modes. Add the path
     * first, then assign one pinned preferred mode to each end. */
    vidpn = args->hRecommendedFunctionalVidPn;
    target = dock_target;
    TgGpuRecordValue("DockRecFvp", 1);
    TgGpuRecordValue("DockRecFvpStep", 1);
    dxgk = &adapter->Engine.Dxgk;
    if (!dxgk->DxgkCbQueryVidPnInterface) {
        TgGpuRecordValue("DockRecFvpStatus", (long)STATUS_DEVICE_NOT_READY);
        return STATUS_DEVICE_NOT_READY;
    }
    s = dxgk->DxgkCbQueryVidPnInterface(vidpn, DXGK_VIDPN_INTERFACE_VERSION_V1, &api);
    if (!NT_SUCCESS(s)) { TgGpuRecordValue("DockRecFvpStatus", (long)s); return s; }
    s = api->pfnGetTopology(vidpn, &topo, &topoApi);
    if (!NT_SUCCESS(s)) { TgGpuRecordValue("DockRecFvpStatus", (long)s); return s; }
    s = topoApi->pfnCreateNewPathInfo(topo, &path);
    if (!NT_SUCCESS(s)) { TgGpuRecordValue("DockRecFvpStatus", (long)s); return s; }
    path->VidPnSourceId = 0;
    path->VidPnTargetId = (D3DDDI_VIDEO_PRESENT_TARGET_ID)target;
    path->ImportanceOrdinal = D3DKMDT_VPPI_PRIMARY;
    path->Content = D3DKMDT_VPPC_GRAPHICS;
    path->VidPnTargetColorBasis = D3DKMDT_CB_SRGB;
    path->VidPnTargetColorCoeffDynamicRanges = (D3DKMDT_COLOR_COEFF_DYNAMIC_RANGES){8, 8, 8, 0};
    path->ContentTransformation.Scaling = D3DKMDT_VPPS_IDENTITY;
    path->ContentTransformation.ScalingSupport.Identity = TRUE;
    path->ContentTransformation.Rotation = D3DKMDT_VPPR_IDENTITY;
    path->ContentTransformation.RotationSupport.Identity = TRUE;
    path->ContentTransformation.RotationSupport.Offset0 = TRUE;
    path->CopyProtection.CopyProtectionType = D3DKMDT_VPPMT_NOPROTECTION;
    path->CopyProtection.CopyProtectionSupport.NoProtection = TRUE;
    path->GammaRamp.Type = D3DDDI_GAMMARAMP_DEFAULT;
    s = topoApi->pfnAddPath(topo, path);
    if (!NT_SUCCESS(s)) {
        (VOID)topoApi->pfnReleasePathInfo(topo, path);
        TgGpuRecordValue("DockRecFvpStatus", (long)s);
        return s;
    }
    TgGpuRecordValue("DockRecFvpStep", 2);
    s = add_pinned_source(api, vidpn, mask);
    if (!NT_SUCCESS(s)) { TgGpuRecordValue("DockRecFvpStatus", (long)s); return s; }
    TgGpuRecordValue("DockRecFvpStep", 3);
    s = add_pinned_target(api, vidpn, target, mask);
    if (!NT_SUCCESS(s)) { TgGpuRecordValue("DockRecFvpStatus", (long)s); return s; }
    TgGpuRecordValue("DockRecFvpStep", 4);
    TgGpuRecordValue("DockRecFvpStatus", 0);
    return STATUS_SUCCESS;
}

static NTSTATUS commit_vidpn_impl(HANDLE context, const DXGKARG_COMMITVIDPN *args)
{
    TG_GPU_ADAPTER *adapter = context;
    PAGED_CODE();
    if (!adapter || !args)
        return STATUS_INVALID_PARAMETER;
    if (args->AffectedVidPnSourceId != 0 && args->AffectedVidPnSourceId != D3DDDI_ID_ALL)
        return STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_SOURCE;
    bool attached;
    ULONG target,mode;
    D3DKMDT_VIDPN_PRESENT_PATH_ROTATION rotation;
    NTSTATUS status = validate_commit(adapter, args->hFunctionalVidPn, false, &attached, &rotation,&target,&mode);
    if (!NT_SUCCESS(status))
        return status;
    /* DSI timings do not rotate. SetVidPnSourceAddress programs the bound
     * primary's dimensions/pitch/orientation atomically, before or after this
     * modeset. Never reinterpret a previous primary using the new path angle. */
    status = TgGpuDockSetTarget(adapter,target,mode,attached && !args->Flags.PathPoweredOff);
    if (NT_SUCCESS(status))
        adapter->Panel.PathRotation = rotation;
    return status;
}

static void fill_timing_result(DXGK_SET_TIMING_PATH_INFO *path)
{
    path->OutputFlags = 0;
    path->TargetState = (DXGK_CONNECTION_CHANGE){
        .ConnectionChangeId = (ULONGLONG)InterlockedIncrement64(&timing_change_id),
        .TargetId = path->VidPnTargetId,
        .ConnectionStatus = TgGpuLinkConfigurationSucceeded,
    };
    /* NONE / SEAMLESS / NONE; these UINT8 enum values are C++-only too. */
    path->DiagnosticInfo = 0x00ffffff;
}

static NTSTATUS set_timings_impl(HANDLE context, DXGKARG_SETTIMINGSFROMVIDPN *args)
{
    TG_GPU_ADAPTER *adapter = context;
    PAGED_CODE();
    if (!adapter || !args || !args->pResultsFlags || args->SetFlags.Value ||
        (args->PathCount && !args->pSetTimingPathInfo))
        return STATUS_INVALID_PARAMETER;
    args->pResultsFlags->Value = 0;
    TgGpuRecordValue("set_timings", 1);
    TgGpuRecordValue("SetTimingsPathCount", (long)args->PathCount);
    if (!args->PathCount)
        return STATUS_SUCCESS;

    /* F1: an internal<->external switch is a two-path SetTimings: the old path
     * is deactivated and the new path activated. Only one active path is
     * legal (one source), all inactive paths are deactivated first, and every
     * path gets a complete result record. */
    ULONG active_count = 0, active_target = 0;
    for (ULONG i = 0; i < args->PathCount; ++i) {
        DXGK_SET_TIMING_PATH_INFO *p = &args->pSetTimingPathInfo[i];
        if (p->VidPnTargetId != adapter->Panel.Boot.TargetId &&
            !TgGpuDockTarget(adapter, p->VidPnTargetId))
            return STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_TARGET;
        if (p->Input.SyncLockGroup || p->Input.SyncLockStyle)
            return STATUS_NOT_SUPPORTED;
        for (ULONG j = 0; j < i; ++j)
            if (args->pSetTimingPathInfo[j].VidPnTargetId == p->VidPnTargetId)
                return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
        if (p->Input.Active) {
            ++active_count;
            active_target = p->VidPnTargetId;
            if (active_count > 1)
                return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
        }
    }
    TgGpuRecordValue("SetTimingsActiveCount", (long)active_count);
    TgGpuRecordValue("SetTimingsActiveTarget", (long)active_target);

    NTSTATUS status = STATUS_SUCCESS;
    /* Deactivate every inactive path before activating the new one. */
    for (ULONG i = 0; i < args->PathCount && NT_SUCCESS(status); ++i) {
        DXGK_SET_TIMING_PATH_INFO *p = &args->pSetTimingPathInfo[i];
        if (p->Input.Active)
            continue;
        status = TgGpuDockSetTarget(adapter, p->VidPnTargetId, 0, FALSE);
        TgGpuRecordValue("SetTimingsDeactivateStatus", (long)status);
    }
    if (NT_SUCCESS(status) && active_count) {
        DXGK_SET_TIMING_PATH_INFO *p = &args->pSetTimingPathInfo[0];
        for (ULONG i = 0; i < args->PathCount; ++i)
            if (args->pSetTimingPathInfo[i].Input.Active) { p = &args->pSetTimingPathInfo[i]; break; }
        D3DKMDT_WIRE_FORMAT_AND_PREFERENCE selected = p->SelectedWireFormat;
        selected.Preference = 0; /* The OS reserves preference in this callback. */
        if (!p->Input.PreserveInherited && (selected.Value != panel_wire_format.Value ||
            p->OutputWireColorSpace != D3DDDI_OUTPUT_WIRE_COLOR_SPACE_G22_P709)) {
            status = STATUS_INVALID_PARAMETER;
        } else {
            bool attached = false;
            ULONG mode = 0;
            D3DKMDT_VIDPN_PRESENT_PATH_ROTATION rotation = adapter->Panel.PathRotation;
            status = validate_target_path(adapter, args->hFunctionalVidPn, p->VidPnTargetId,
                p->Input.PreserveInherited != 0, &attached, &rotation, &mode);
            if (NT_SUCCESS(status) && !attached && !p->Input.PreserveInherited)
                status = STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
            if (NT_SUCCESS(status) && !attached && TgGpuDockTarget(adapter, p->VidPnTargetId))
                status = STATUS_NOT_SUPPORTED;
            if (NT_SUCCESS(status)) {
                status = TgGpuDockSetTarget(adapter, p->VidPnTargetId, mode, TRUE);
                if (NT_SUCCESS(status) && attached)
                    adapter->Panel.PathRotation = rotation;
            }
        }
    }
    for (ULONG i = 0; i < args->PathCount; ++i)
        fill_timing_result(&args->pSetTimingPathInfo[i]);
    return status;
}

static NTSTATUS source_visibility_impl(HANDLE context,
    const DXGKARG_SETVIDPNSOURCEVISIBILITY *args)
{
    PAGED_CODE();
    if (!context || !args)
        return STATUS_INVALID_PARAMETER;
    if (args->VidPnSourceId != 0)
        return STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_SOURCE;
    return TgGpuDockSetVisibility(context, args->Visible);
}

static NTSTATUS update_active_path_impl(HANDLE context,
    const DXGKARG_UPDATEACTIVEVIDPNPRESENTPATH *args)
{
    TG_GPU_ADAPTER *adapter = context;
    PAGED_CODE();
    if (!adapter || !args)
        return STATUS_INVALID_PARAMETER;
    const D3DKMDT_VIDPN_PRESENT_PATH *path = &args->VidPnPresentPathInfo;
    if (!supported_path(adapter, path))
        return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    if (path->GammaRamp.Type != D3DDDI_GAMMARAMP_DEFAULT &&
        path->GammaRamp.Type != D3DDDI_GAMMARAMP_UNINITIALIZED)
        return STATUS_NOT_SUPPORTED;
    if (!adapter->Panel.Dc.owned)
        return STATUS_DEVICE_NOT_READY;
    const D3DKMDT_VIDPN_PRESENT_PATH_ROTATION rotation=path->ContentTransformation.Rotation;
    if (!fixed_rotation(rotation))
        return STATUS_GRAPHICS_PATH_CONTENT_GEOMETRY_TRANSFORMATION_NOT_SUPPORTED;
    /* A smooth path change updates mode metadata consumed by future requests; it neither
     * reinterprets old pixels nor disables output. DWM/GPU completion and
     * the subsequent actual primary latch still control frame retirement. */
    adapter->Panel.PathRotation=rotation;
    return STATUS_SUCCESS;
}

static void trace_display(const TG_GPU_ADAPTER *adapter, ULONG operation, ULONG phase,
    NTSTATUS status, ULONG before, ULONG path, ULONG rotation, ULONG flags)
{
    if (!adapter) return;
    const TG_GPU_DISPLAY_EVENT event={.Version=1,.Operation=operation,
        .AdapterLuid=adapter->Engine.AdapterLuid,.Status=status,.Phase=phase,
        .PathId=path,.RequestedRotation=rotation,.BeforeRotation=before,
        .AfterRotation=adapter->Panel.PathRotation,
        .SourceVisible=adapter->Panel.SourceVisible,.TargetActive=adapter->Panel.TargetActive,.Flags=flags};
    TgGpuTraceDisplay(&event);
}

/* Pair every return, including validation failures, with its real entry.
 * No topology queries, MMIO, disk writes or extra GPU commands for tracing. */
#define DISPLAY_WRAPPER(name, type, operation, path_id, rotation, input_flags) \
static NTSTATUS APIENTRY name(HANDLE context, type *args) \
{ \
    const TG_GPU_ADAPTER *adapter=context; \
    const ULONG before=adapter?adapter->Panel.PathRotation:0; \
    const ULONG path=args?(path_id):0, angle=args?(rotation):0, flags=args?(input_flags):0; \
    trace_display(adapter,operation,0,STATUS_PENDING,before,path,angle,flags); \
    NTSTATUS status=name##_impl(context,args); \
    trace_display(adapter,operation,1,status,before,path,angle,flags); \
    return status; \
}
DISPLAY_WRAPPER(commit_vidpn,const DXGKARG_COMMITVIDPN,TgGpuDisplayCommit,
    args->AffectedVidPnSourceId,0,args->Flags.PathPowerTransition | (args->Flags.PathPoweredOff<<1))
DISPLAY_WRAPPER(set_timings,DXGKARG_SETTIMINGSFROMVIDPN,TgGpuDisplaySetTimings,
    args->PathCount && args->pSetTimingPathInfo ? args->pSetTimingPathInfo[0].VidPnTargetId : 0,
    0,((args->PathCount & 0xff) << 8) | (args->SetFlags.Value & 0xff))
DISPLAY_WRAPPER(update_active_path,const DXGKARG_UPDATEACTIVEVIDPNPRESENTPATH,TgGpuDisplayUpdatePath,
    args->VidPnPresentPathInfo.VidPnSourceId,args->VidPnPresentPathInfo.ContentTransformation.Rotation,
    args->VidPnPresentPathInfo.ContentTransformation.Scaling)
DISPLAY_WRAPPER(source_visibility,const DXGKARG_SETVIDPNSOURCEVISIBILITY,TgGpuDisplayVisibility,
    args->VidPnSourceId,0,args->Visible)
#undef DISPLAY_WRAPPER

void TgGpuRegisterPanelVidPn(DRIVER_INITIALIZATION_DATA *ddis)
{
    ddis->DxgkDdiIsSupportedVidPn = is_supported;
    ddis->DxgkDdiQueryVidPnHWCapability = query_hardware_capability;
    ddis->DxgkDdiEnumVidPnCofuncModality = enumerate_modes;
    ddis->DxgkDdiRecommendFunctionalVidPn = recommend_functional;
    ddis->DxgkDdiCommitVidPn = commit_vidpn;
    ddis->DxgkDdiSetTimingsFromVidPn = set_timings;
    ddis->DxgkDdiSetVidPnSourceVisibility = source_visibility;
    ddis->DxgkDdiUpdateActiveVidPnPresentPath = update_active_path;
}
