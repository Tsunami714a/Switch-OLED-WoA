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

/* Find one path by target in a (possibly multi-path) functional VidPn: both
 * SetTimingsFromVidPn and the F12 multi-path DDIs carry multiple paths. */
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

/* F12: acquire every path in a topology (up to max) so IsSupported/Enum/
 * ValidateCommit can reason about multi-path topologies instead of rejecting
 * count!=1 before seeing the targets. Release with release_all_paths(). */
static NTSTATUS acquire_all_paths(TG_GPU_ADAPTER *adapter, D3DKMDT_HVIDPN vidpn,
    PANEL_PATH *paths, ULONG max, ULONG *count)
{
    *count = 0;
    if (!vidpn)
        return STATUS_SUCCESS;
    const DXGKRNL_INTERFACE *dxgk = &adapter->Engine.Dxgk;
    if (!dxgk->DxgkCbQueryVidPnInterface)
        return STATUS_DEVICE_NOT_READY;
    const DXGK_VIDPN_INTERFACE *api = NULL;
    D3DKMDT_HVIDPNTOPOLOGY topo = NULL;
    const DXGK_VIDPNTOPOLOGY_INTERFACE *topo_api = NULL;
    NTSTATUS status = dxgk->DxgkCbQueryVidPnInterface(vidpn,
        DXGK_VIDPN_INTERFACE_VERSION_V1, &api);
    if (!NT_SUCCESS(status))
        return status;
    status = api->pfnGetTopology(vidpn, &topo, &topo_api);
    if (!NT_SUCCESS(status))
        return status;
    SIZE_T num = 0;
    status = topo_api->pfnGetNumPaths(topo, &num);
    if (!NT_SUCCESS(status))
        return status;
    if (num > max)
        return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    if (!num)
        return STATUS_SUCCESS;
    const D3DKMDT_VIDPN_PRESENT_PATH *current = NULL;
    status = topo_api->pfnAcquireFirstPathInfo(topo, &current);
    for (ULONG i = 0; NT_SUCCESS(status) && current && i < num; ++i) {
        paths[i].VidPn = api;
        paths[i].Topology = topo_api;
        paths[i].Handle = topo;
        paths[i].Path = current;
        *count = i + 1;
        if (i + 1 < num) {
            const D3DKMDT_VIDPN_PRESENT_PATH *next = NULL;
            status = topo_api->pfnAcquireNextPathInfo(topo, current, &next);
            current = next;
        } else {
            current = NULL;
        }
    }
    if (!NT_SUCCESS(status) || *count != num) {
        for (ULONG i = 0; i < *count; ++i)
            if (paths[i].Path)
                (VOID)paths[i].Topology->pfnReleasePathInfo(paths[i].Handle, paths[i].Path);
        *count = 0;
        return NT_SUCCESS(status) ? STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY : status;
    }
    return STATUS_SUCCESS;
}

static void release_all_paths(PANEL_PATH *paths, ULONG count)
{
    for (ULONG i = 0; i < count; ++i) {
        if (paths[i].Path && paths[i].Topology)
            (VOID)paths[i].Topology->pfnReleasePathInfo(paths[i].Handle, paths[i].Path);
        paths[i].Path = NULL;
    }
}

static bool supported_path(const TG_GPU_ADAPTER *adapter, const D3DKMDT_VIDPN_PRESENT_PATH *path)
{
    const D3DKMDT_VIDPN_PRESENT_PATH_TRANSFORMATION *x = &path->ContentTransformation;
    const BOOLEAN external=TgGpuDockTarget(adapter,path->VidPnTargetId);
    /* F12.1/39.5: Windows external-only / second-screen can place the external
     * target on source1 (source0 remapped to internal). Accept source0 or
     * source1 for the external target; internal target0 remains source0 only. */
    return (path->VidPnSourceId == 0 || (external && path->VidPnSourceId == 1)) &&
        (path->VidPnTargetId == adapter->Panel.Boot.TargetId || external) &&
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
    D3DDDI_VIDEO_PRESENT_SOURCE_ID source_id, BOOLEAN external,enum panel_mode_state *state)
{
    const DXGK_VIDPNSOURCEMODESET_INTERFACE *modes;
    D3DKMDT_HVIDPNSOURCEMODESET set;
    NTSTATUS status = api->pfnAcquireSourceModeSet(vidpn, source_id, &set, &modes);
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
    D3DDDI_VIDEO_PRESENT_SOURCE_ID source_id, D3DDDIFORMAT format, ULONG mask, BOOLEAN native)
{
    const DXGK_VIDPNSOURCEMODESET_INTERFACE *modes;
    D3DKMDT_HVIDPNSOURCEMODESET set;
    NTSTATUS status = api->pfnCreateNewSourceModeSet(vidpn, source_id, &set, &modes);
    if (!NT_SUCCESS(status))
        return status;
    /* CDD enumerates A8R8G8B8 for a 32-bit GDI desktop. The firmware may
     * hand over X8R8G8B8, which the panel can scan with the same pitch. */
    const D3DDDIFORMAT formats[] = {format, D3DDDIFMT_A8R8G8B8};
    const UINT count = format == D3DDDIFMT_A8R8G8B8 ? 1 : 2;
    for (UINT selection=0;selection<=2&&NT_SUCCESS(status);++selection) {
      if(selection==0 ? !native : !(mask&selection))continue;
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
        status = api->pfnAssignSourceModeSet(vidpn, source_id, set);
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

/* F12: validate external path modes. require_pinned is true at CommitVidPn
 * (inherited=false) and false in IsSupported/Enum. */
static NTSTATUS validate_external_modes(TG_GPU_ADAPTER *adapter, D3DKMDT_HVIDPN vidpn,
    const PANEL_PATH *path, BOOLEAN require_pinned, ULONG *mode_id,
    D3DKMDT_VIDPN_PRESENT_PATH_ROTATION *rotation)
{
    TgGpuRecordValue("IsSupExt", 1);
    TgGpuRecordValue("IsSupExtCount",(long)InterlockedIncrement(&adapter->Dock.IsSupExtCount));
    TgGpuRecordValue("IsSupExtReqPinned", require_pinned ? 1 : 0);
    if (!supported_path(adapter, path->Path)) {
        TgGpuRecordValue("IsSupExtPerPath", 0);
        TgGpuRecordValue("IsSupExtStatus", (long)STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY);
        return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    }
    TgGpuRecordValue("IsSupExtPerPath", 1);
    const D3DDDI_VIDEO_PRESENT_TARGET_ID target = path->Path->VidPnTargetId;
    enum panel_mode_state source = PanelModeUnpinned, target_mode = PanelModeUnpinned;
    NTSTATUS status = pinned_source(path->VidPn, vidpn, path->Path->VidPnSourceId, TRUE, &source);
    if (!NT_SUCCESS(status))
        source = PanelModeUnpinned; /* shared source0 may be internal/pinned elsewhere */
    status = pinned_target(path->VidPn, vidpn, target, TRUE, &target_mode);
    if (!NT_SUCCESS(status)) {
        TgGpuRecordValue("IsSupExtStatus", (long)status);
        return status;
    }
    ULONG mask = TgGpuDockModes(adapter);
    TgGpuRecordValue("IsSupExtSrc", (long)source);
    TgGpuRecordValue("IsSupExtTgt", (long)target_mode);
    TgGpuRecordValue("IsSupExtSrcPinned", source != PanelModeUnpinned ? 1 : 0);
    TgGpuRecordValue("IsSupExtTgtPinned", target_mode != PanelModeUnpinned ? 1 : 0);
    TgGpuRecordValue("IsSupExtMask", (long)mask);

    /* 39.17: Clone/Extend are rejected by topology before this. External-only
     * must use a real external source layout: Unpinned, or a pinned dock mode
     * consistent with the target. Native/Unsupported source modes (e.g. the
     * portrait internal 720x1280) are rejected; DC B cannot output 720x1280. */
    if (target_mode == PanelModeUnsupported || !mask ||
        (target_mode != PanelModeUnpinned && !(mask & dock_mode(target_mode)))) {
        TgGpuRecordValue("IsSupExtStatus", (long)STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY);
        return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    }
    if (require_pinned && target_mode == PanelModeUnpinned) {
        TgGpuRecordValue("IsSupExtStatus", (long)STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY);
        return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    }
    if (source == PanelModeNative || source == PanelModeUnsupported) {
        TgGpuRecordValue("IsSupExtStatus", (long)STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY);
        return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    }
    if (source != PanelModeUnpinned) {
        if (!(mask & dock_mode(source)) ||
            (target_mode != PanelModeUnpinned && source != target_mode)) {
            TgGpuRecordValue("IsSupExtStatus", (long)STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY);
            return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
        }
    }
    if (mode_id)
        *mode_id = target_mode == PanelModeUnpinned ? 0 : dock_mode(target_mode);
    if (rotation)
        *rotation = path_rotation(path->Path);
    InterlockedExchange(&adapter->Dock.IsSupExtResult1,1);
    TgGpuRecordValue("IsSupExtResult1",1);
    TgGpuRecordValue("IsSupExtStatus", 0);
    return STATUS_SUCCESS;
}

static NTSTATUS validate_internal_modes(TG_GPU_ADAPTER *adapter, D3DKMDT_HVIDPN vidpn,
    const PANEL_PATH *path, BOOLEAN require_pinned)
{
    if (!supported_path(adapter, path->Path))
        return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    enum panel_mode_state source, target;
    NTSTATUS status = pinned_source(path->VidPn, vidpn, path->Path->VidPnSourceId, FALSE, &source);
    if (NT_SUCCESS(status))
        status = pinned_target(path->VidPn, vidpn, path->Path->VidPnTargetId, FALSE, &target);
    if (!NT_SUCCESS(status))
        return status;
    if (source == PanelModeUnsupported || target == PanelModeUnsupported)
        return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    if (source != PanelModeUnpinned && target != PanelModeUnpinned && source != target)
        return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    if (require_pinned && (source == PanelModeUnpinned || target == PanelModeUnpinned))
        return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    return STATUS_SUCCESS;
}

static NTSTATUS update_path_support(const DXGKARG_ENUMVIDPNCOFUNCMODALITY *args,
    const PANEL_PATH *path, BOOLEAN external,
    D3DKMDT_VIDPN_PRESENT_PATH_ROTATION rotation)
{
    D3DKMDT_VIDPN_PRESENT_PATH update = *path->Path;
    /* 39.6: report transform support unconditionally. Previously, when the
     * current rotation was fixed (identity/90/180/270) the RotationSupport
     * block was skipped, so Windows saw only the current rotation and greyed
     * out Settings resolution/rotation. Internal target now always advertises
     * identity+90+180+270 (+Offset0); external remains identity only. This
     * applies to every EnumPivot type, including SCALING/ROTATION pivots. */
    update.ContentTransformation.ScalingSupport =
        (D3DKMDT_VIDPN_PRESENT_PATH_SCALING_SUPPORT){.Identity = 1};
    update.ContentTransformation.RotationSupport = external
        ? (D3DKMDT_VIDPN_PRESENT_PATH_ROTATION_SUPPORT){.Identity = 1, .Offset0 = 1}
        : (D3DKMDT_VIDPN_PRESENT_PATH_ROTATION_SUPPORT){.Identity = 1, .Rotate90 = 1,
            .Rotate180 = 1, .Rotate270 = 1, .Offset0 = 1};
    const ULONG rot_bits = (external ? 0x1u : 0xFu);
    TgGpuRecordValue("RotSupport", (long)rot_bits);
    TgGpuRecordValue("PathRot", (long)rotation);
    TgGpuRecordValue("EnumPivot", (long)args->EnumPivotType);
    TgGpuRecordValue("EnumPivotTarget",
        (args->EnumPivotType == D3DKMDT_EPT_VIDPNTARGET ||
         args->EnumPivotType == D3DKMDT_EPT_SCALING ||
         args->EnumPivotType == D3DKMDT_EPT_ROTATION)
        ? (long)args->EnumPivot.VidPnTargetId : -1);
    return path->Topology->pfnUpdatePathSupportInfo(path->Handle, &update);
}

/* 39.17 topology classification (see Claude OSENUM audit):
 *   Internal = s0->t0 only; External = external-only (s1->t1 or valid s0->t1);
 *   Extend = s0->t0 + s1->t1; Clone = s0->t0 + s0->t1.
 * Clone is NOT external-only: with one source it is a clone and the external
 * DC cannot scan the portrait internal source. Extend is rejected too because
 * the hardware has only one active output (SetTimings forbids >1 active). */
enum panel_topology { PT_Internal=0, PT_External=1, PT_Extend=2, PT_Clone=3, PT_Invalid=4 };
static enum panel_topology classify_topology(TG_GPU_ADAPTER *adapter,
    const PANEL_PATH *paths, ULONG count)
{
    BOOLEAN internal_seen=FALSE, external_seen=FALSE;
    ULONG internal_src=0, external_src=0;
    if(count>2)return PT_Invalid;
    if(count==0)return PT_Internal;
    for(ULONG i=0;i<count;++i) {
        const D3DKMDT_VIDPN_PRESENT_PATH *p=paths[i].Path;
        if(TgGpuDockTarget(adapter,p->VidPnTargetId)) {
            if(external_seen)return PT_Invalid;
            external_seen=TRUE; external_src=p->VidPnSourceId;
        } else if(p->VidPnTargetId==adapter->Panel.Boot.TargetId) {
            if(internal_seen)return PT_Invalid;
            internal_seen=TRUE; internal_src=p->VidPnSourceId;
        } else return PT_Invalid;
    }
    if(external_seen&&!internal_seen)return PT_External;
    if(internal_seen&&!external_seen)return internal_src==0?PT_Internal:PT_Invalid;
    if(internal_src==0&&external_src==0)return PT_Clone;
    if(internal_src==0&&external_src==1)return PT_Extend;
    return PT_Invalid;
}

static NTSTATUS APIENTRY is_supported(HANDLE context, DXGKARG_ISSUPPORTEDVIDPN *args)
{
    TG_GPU_ADAPTER *adapter = context;
    PAGED_CODE();
    if (!adapter || !args)
        return STATUS_INVALID_PARAMETER;
    TgGpuRecordValue("IsSupVidPn", 1);
    args->IsVidPnSupported = FALSE;
    TgGpuRecordValue("IsSupVidPnResult", 0);
    TgGpuRecordValue("IsSupResult", 0);
    if (!adapter->Panel.Dc.owned)
        return STATUS_DEVICE_NOT_READY;
    TgGpuRecordValue("IsSupVidPnPaths", 0);
    TgGpuRecordValue("IsSupVidPnTargets", 0);
    TgGpuRecordValue("IsSupVidPnSrc0", -1);
    TgGpuRecordValue("IsSupVidPnSrc1", -1);
    TgGpuRecordValue("IsSupVidPnActive0", -1);
    TgGpuRecordValue("IsSupVidPnActive1", -1);
    PANEL_PATH paths[2] = {0};
    ULONG count = 0;
    NTSTATUS status = acquire_all_paths(adapter, args->hDesiredVidPn, paths, 2, &count);
    TgGpuRecordValue("IsSupVidPnPaths", (long)count);
    /* IsSupVidPnReason / IsSupReason: 0=ok, 1=count>2/invalid topology,
     * 2=bad source, 3=bad target, 4=duplicate target, 5=external validate,
     * 6=internal validate, 7=reserved, 8=source1 on internal target,
     * 9=acquire error, 10=Clone (s0->t0+s0->t1), 11=Extend unsupported,
     * 12=invalid topology. */
    ULONG reason = 0;
    if (status == STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY) {
        TgGpuRecordValue("IsSupVidPnReason", 1);
        TgGpuRecordValue("IsSupReason", 1);
        return STATUS_SUCCESS;
    }
    if (!NT_SUCCESS(status)) {
        TgGpuRecordValue("IsSupVidPnReason", 9);
        TgGpuRecordValue("IsSupReason", 9);
        return status;
    }
    if (!count) {
        args->IsVidPnSupported = TRUE;
        TgGpuRecordValue("IsSupTopology", PT_Internal);
        TgGpuRecordValue("IsSupVidPnReason", 0);
        TgGpuRecordValue("IsSupReason", 0);
        TgGpuRecordValue("IsSupVidPnResult", 1);
        TgGpuRecordValue("IsSupResult", 1);
        return STATUS_SUCCESS;
    }

    BOOLEAN supported = TRUE;
    ULONG external_index = 0;
    D3DDDI_VIDEO_PRESENT_TARGET_ID targets[2] = {0};
    ULONG rotations[2] = {0}, scalings[2] = {0};
    D3DDDI_VIDEO_PRESENT_SOURCE_ID sources[2] = {0};
    for (ULONG i = 0; i < count; ++i) {
        const D3DKMDT_VIDPN_PRESENT_PATH *path = paths[i].Path;
        targets[i] = path->VidPnTargetId;
        sources[i] = path->VidPnSourceId;
        rotations[i] = (ULONG)path->ContentTransformation.Rotation;
        scalings[i] = (ULONG)path->ContentTransformation.Scaling;
        const BOOLEAN external = TgGpuDockTarget(adapter, path->VidPnTargetId);
        if (path->VidPnTargetId != adapter->Panel.Boot.TargetId && !external) {
            supported = FALSE; if (!reason) reason = 3;
        } else if (external) {
            if (path->VidPnSourceId != 0 && path->VidPnSourceId != 1) {
                supported = FALSE; if (!reason) reason = 2;
            }
            external_index = i;
        } else {
            if (path->VidPnSourceId != 0) {
                supported = FALSE; if (!reason) reason = 8;
            }
        }
        for (ULONG j = 0; j < i; ++j)
            if (targets[j] == targets[i]) {
                supported = FALSE; if (!reason) reason = 4;
            }
    }
    const enum panel_topology topo = classify_topology(adapter, paths, count);
    TgGpuRecordValue("IsSupTopology", (long)topo);
    TgGpuRecordValue("IsSupVidPnTargets", (long)(targets[0] | (count > 1 ? (targets[1] << 8) : 0)));
    TgGpuRecordValue("IsSupVidPnTarget0", (long)targets[0]);
    TgGpuRecordValue("IsSupVidPnTarget1", count > 1 ? (long)targets[1] : -1);
    TgGpuRecordValue("IsSupVidPnSrc0", (long)sources[0]);
    TgGpuRecordValue("IsSupVidPnSrc1", count > 1 ? (long)sources[1] : -1);
    TgGpuRecordValue("IsSupVidPnRot0", (long)rotations[0]);
    TgGpuRecordValue("IsSupVidPnRot1", count > 1 ? (long)rotations[1] : -1);
    TgGpuRecordValue("IsSupVidPnScale0", (long)scalings[0]);
    TgGpuRecordValue("IsSupVidPnScale1", count > 1 ? (long)scalings[1] : -1);

    if (supported) {
        if (topo == PT_Clone) {
            /* s0->t0 + s0->t1 = Clone; external DC cannot scan the portrait
             * internal source. Reject with reason 10 (was the 57 probes). */
            supported = FALSE; reason = 10;
        } else if (topo == PT_Extend) {
            /* s0->t0 + s1->t1 = Extend needs 2 active paths; hardware/SetTimings
             * supports only one active. Reject with reason 11. */
            supported = FALSE; reason = 11;
        } else if (topo == PT_External) {
            if (!NT_SUCCESS(validate_external_modes(adapter,
                    args->hDesiredVidPn, &paths[external_index], FALSE, NULL, NULL))) {
                supported = FALSE; reason = 5;
            }
        } else if (topo == PT_Internal) {
            if (!NT_SUCCESS(validate_internal_modes(adapter,
                    args->hDesiredVidPn, &paths[0], FALSE))) {
                supported = FALSE; reason = 6;
            }
        } else {
            supported = FALSE; reason = 12;
        }
    }
    args->IsVidPnSupported = supported;
    TgGpuRecordValue("IsSupVidPnReason", (long)reason);
    TgGpuRecordValue("IsSupReason", (long)reason);
    TgGpuRecordValue("IsSupVidPnResult", (long)args->IsVidPnSupported);
    TgGpuRecordValue("IsSupResult", (long)args->IsVidPnSupported);
    release_all_paths(paths, count);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY query_hardware_capability(HANDLE context, DXGKARG_QUERYVIDPNHWCAPABILITY *args)
{
    const TG_GPU_ADAPTER *adapter = context;
    PAGED_CODE();
    TgGpuRecordValue("QHwCaps", 1);
    if (!adapter || !args || !args->hFunctionalVidPn)
        return STATUS_INVALID_PARAMETER;
    if (!adapter->Panel.Dc.owned)
        return STATUS_DEVICE_NOT_READY;
    if (args->SourceId != 0 && args->SourceId != 1)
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
    TgGpuRecordValue("EnumCount",(long)InterlockedIncrement(&adapter->Dock.EnumCount));
    if (!adapter->Panel.Dc.owned)
        return STATUS_DEVICE_NOT_READY;
    D3DKMDT_HVIDPN vidpn = args->hConstrainingVidPn;
    PANEL_PATH paths[2] = {0};
    ULONG count = 0;
    NTSTATUS status = acquire_all_paths(adapter, vidpn, paths, 2, &count);
    TgGpuRecordValue("EnumPaths", (long)count);
    { ULONG oldmax=adapter->Dock.EnumPathsMax;
      while(count>oldmax&&InterlockedCompareExchange(&adapter->Dock.EnumPathsMax,(LONG)count,(LONG)oldmax)!= (LONG)oldmax)
          oldmax=adapter->Dock.EnumPathsMax;
      TgGpuRecordValue("EnumPathsMax",(long)adapter->Dock.EnumPathsMax); }
    TgGpuRecordValue("EnumResult", (long)status);
    if (!NT_SUCCESS(status) || !count) {
        release_all_paths(paths, count);
        return status;
    }

    ULONG external_index = 0, internal_index = 0;
    BOOLEAN external_seen = FALSE, internal_seen = FALSE;
    for (ULONG i = 0; i < count; ++i) {
        if (TgGpuDockTarget(adapter, paths[i].Path->VidPnTargetId)) {
            external_seen = TRUE; external_index = i;
        } else {
            internal_seen = TRUE; internal_index = i;
        }
    }
    for (ULONG i = 0; i < count; ++i) {
        if (TgGpuDockTarget(adapter, paths[i].Path->VidPnTargetId)) {
            InterlockedExchange(&adapter->Dock.EnumSawTarget1,1);
            InterlockedExchange(&adapter->Dock.EnumSawExternal,1);
        }
    }
    const enum panel_topology topo = classify_topology(adapter, paths, count);
    TgGpuRecordValue("EnumTopology", (long)topo);
    const LONG enum_t1 = external_seen ? (long)paths[external_index].Path->VidPnTargetId : -1;
    TgGpuRecordValue("EnumSawTarget1",(long)adapter->Dock.EnumSawTarget1);
    TgGpuRecordValue("EnumSawExternal",(long)adapter->Dock.EnumSawExternal);
    TgGpuRecordValue("EnumTarget0", (long)paths[0].Path->VidPnTargetId);
    /* 39.17: EnumTarget1 means the external target when present (not paths[1]).
     * External-only has one path (s1->t1): EnumPaths=1, EnumTarget1=1,
     * EnumTarget=1. Clone/Extend are not enumerated for target1. */
    TgGpuRecordValue("EnumTarget1", enum_t1);
    TgGpuRecordValue("EnumSrc0", (long)paths[0].Path->VidPnSourceId);
    TgGpuRecordValue("EnumSrc1", count > 1 ? (long)paths[1].Path->VidPnSourceId : -1);
    TgGpuRecordValue("EnumPivot", (long)args->EnumPivotType);
    TgGpuRecordValue("EnumPivotTarget",
        (args->EnumPivotType == D3DKMDT_EPT_VIDPNTARGET ||
         args->EnumPivotType == D3DKMDT_EPT_SCALING ||
         args->EnumPivotType == D3DKMDT_EPT_ROTATION)
        ? (long)args->EnumPivot.VidPnTargetId : -1);
    TgGpuRecordValue("PathRot0", (long)path_rotation(paths[0].Path));
    TgGpuRecordValue("PathRot1", count > 1 ? (long)path_rotation(paths[1].Path) : -1);
    TgGpuRecordValue("RotSupport0", (long)(TgGpuDockTarget(adapter, paths[0].Path->VidPnTargetId) ? 0x1 : 0xF));
    TgGpuRecordValue("RotSupport1", count > 1
        ? (long)(TgGpuDockTarget(adapter, paths[1].Path->VidPnTargetId) ? 0x1 : 0xF) : -1);
    ULONG enum_target = (topo==PT_External)?(ULONG)enum_t1:0;
    if (topo == PT_Clone || topo == PT_Extend || topo == PT_Invalid) {
        TgGpuRecordValue("EnumTarget", (long)enum_target);
        TgGpuRecordValue("EnumResult", (long)STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY);
        release_all_paths(paths, count);
        return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    }

    if (external_seen) {
        PANEL_PATH *ext = &paths[external_index];
        enum_target = ext->Path->VidPnTargetId;
        const D3DDDI_VIDEO_PRESENT_SOURCE_ID ext_source = ext->Path->VidPnSourceId;
        const BOOLEAN ext_source_pivot = args->EnumPivotType == D3DKMDT_EPT_VIDPNSOURCE &&
            args->EnumPivot.VidPnSourceId == ext_source;
        enum panel_mode_state source_mode, target_mode;
        status = pinned_source(ext->VidPn, vidpn, ext_source, TRUE, &source_mode);
        if (NT_SUCCESS(status))
            status = pinned_target(ext->VidPn, vidpn, enum_target, TRUE, &target_mode);
        ULONG dock_mask = TgGpuDockModes(adapter);
        if (NT_SUCCESS(status) && dock_mask) {
            if (source_mode != PanelModeUnpinned) dock_mask &= dock_mode(source_mode);
            if (target_mode != PanelModeUnpinned) dock_mask &= dock_mode(target_mode);
        }
        if (!NT_SUCCESS(status) || !dock_mask || target_mode == PanelModeUnsupported ||
            source_mode == PanelModeUnsupported || source_mode == PanelModeNative) {
            status = STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
        } else {
            /* 39.17: external-only source must be Unpinned or a dock-mode match
             * (strict source rule, same as validate_external_modes). */
            BOOLEAN include_internal = FALSE;
            enum panel_mode_state internal_source = PanelModeUnsupported;
            enum panel_mode_state internal_target = PanelModeUnsupported;
            if (internal_seen) {
                PANEL_PATH *in = &paths[internal_index];
                if (NT_SUCCESS(pinned_source(in->VidPn, vidpn, in->Path->VidPnSourceId, FALSE, &internal_source)) &&
                    NT_SUCCESS(pinned_target(in->VidPn, vidpn, in->Path->VidPnTargetId, FALSE, &internal_target)) &&
                    internal_source != PanelModeUnsupported && internal_target != PanelModeUnsupported)
                    include_internal = TRUE;
            }
            const BOOLEAN target_pivot = args->EnumPivotType == D3DKMDT_EPT_VIDPNTARGET &&
                args->EnumPivot.VidPnTargetId == enum_target;
            if (source_mode == PanelModeUnpinned && !ext_source_pivot)
                status = add_source(ext->VidPn, vidpn, ext_source,
                    adapter->Panel.Boot.ColorFormat, dock_mask, include_internal);
            if (NT_SUCCESS(status) && target_mode == PanelModeUnpinned && !target_pivot)
                status = add_target(ext->VidPn, vidpn, enum_target, dock_mask);
            if (NT_SUCCESS(status) && include_internal) {
                PANEL_PATH *in = &paths[internal_index];
                const BOOLEAN in_source_pivot = args->EnumPivotType == D3DKMDT_EPT_VIDPNSOURCE &&
                    args->EnumPivot.VidPnSourceId == in->Path->VidPnSourceId;
                const BOOLEAN in_target_pivot = args->EnumPivotType == D3DKMDT_EPT_VIDPNTARGET &&
                    args->EnumPivot.VidPnTargetId == in->Path->VidPnTargetId;
                if (internal_source == PanelModeUnpinned && !in_source_pivot)
                    status = add_source(in->VidPn, vidpn, in->Path->VidPnSourceId,
                        adapter->Panel.Boot.ColorFormat, 0, TRUE);
                if (NT_SUCCESS(status) && internal_target == PanelModeUnpinned && !in_target_pivot)
                    status = add_target(in->VidPn, vidpn, in->Path->VidPnTargetId, 0);
                if (NT_SUCCESS(status))
                    status = update_path_support(args, in, FALSE, path_rotation(in->Path));
                if (NT_SUCCESS(status))
                    TgGpuRecordValue("EnumInternalTarget", (long)in->Path->VidPnTargetId);
            }
            if (NT_SUCCESS(status))
                status = update_path_support(args, ext, TRUE, path_rotation(ext->Path));
        }
    } else if (internal_seen && count == 1) {
        PANEL_PATH *in = &paths[internal_index];
        enum_target = in->Path->VidPnTargetId;
        const D3DDDI_VIDEO_PRESENT_SOURCE_ID in_source = in->Path->VidPnSourceId;
        const BOOLEAN source_pivot = args->EnumPivotType == D3DKMDT_EPT_VIDPNSOURCE &&
            args->EnumPivot.VidPnSourceId == in_source;
        enum panel_mode_state source_mode, target_mode;
        status = pinned_source(in->VidPn, vidpn, in_source, FALSE, &source_mode);
        if (NT_SUCCESS(status))
            status = pinned_target(in->VidPn, vidpn, enum_target, FALSE, &target_mode);
        if (!NT_SUCCESS(status) || source_mode == PanelModeUnsupported ||
            target_mode == PanelModeUnsupported) {
            status = STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
        } else {
            const BOOLEAN target_pivot = args->EnumPivotType == D3DKMDT_EPT_VIDPNTARGET &&
                args->EnumPivot.VidPnTargetId == enum_target;
            if (source_mode == PanelModeUnpinned && !source_pivot)
                status = add_source(in->VidPn, vidpn, in_source,
                    adapter->Panel.Boot.ColorFormat, 0, TRUE);
            if (NT_SUCCESS(status) && target_mode == PanelModeUnpinned && !target_pivot)
                status = add_target(in->VidPn, vidpn, enum_target, 0);
            if (NT_SUCCESS(status))
                status = update_path_support(args, in, FALSE, path_rotation(in->Path));
        }
    } else {
        status = STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    }
    TgGpuRecordValue("EnumTarget", (long)enum_target);
    TgGpuRecordValue("EnumResult", (long)status);
    release_all_paths(paths, count);
    return status;
}

static NTSTATUS validate_commit(TG_GPU_ADAPTER *adapter, D3DKMDT_HVIDPN vidpn,
    bool inherited, bool *attached, D3DKMDT_VIDPN_PRESENT_PATH_ROTATION *rotation,
    ULONG *target_uid,ULONG *mode_id,ULONG *source_id)
{
    *attached = false;
    *mode_id = 0;
    *source_id = 0;
    *target_uid = adapter->Dock.Selected ? adapter->Dock.Target : adapter->Panel.Boot.TargetId;
    if (rotation)
        *rotation = D3DKMDT_VPPR_IDENTITY;
    TgGpuRecordValue("ValidatePaths", 0);
    TgGpuRecordValue("ValidateResult", 0);
    PANEL_PATH paths[2] = {0};
    ULONG count = 0;
    NTSTATUS status = acquire_all_paths(adapter, vidpn, paths, 2, &count);
    TgGpuRecordValue("ValidatePaths", (long)count);
    if (!NT_SUCCESS(status) || !count) {
        if (NT_SUCCESS(status)) {
            TgGpuRecordValue("ValidateTopology", PT_Internal);
            TgGpuRecordValue("ValidateResult", (long)STATUS_SUCCESS);
            release_all_paths(paths, count);
            return STATUS_SUCCESS;
        }
        TgGpuRecordValue("ValidateResult", (long)status);
        return status;
    }

    const enum panel_topology topo = classify_topology(adapter, paths, count);
    TgGpuRecordValue("ValidateTopology", (long)topo);
    if (topo != PT_Internal && topo != PT_External) {
        /* Clone (s0->t0+s0->t1) / Extend (s0->t0+s1->t1) / invalid: reject. */
        TgGpuRecordValue("ValidateResult", (long)STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY);
        release_all_paths(paths, count);
        return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    }
    ULONG external_index = 0;
    for (ULONG i = 0; i < count; ++i) {
        const D3DKMDT_VIDPN_PRESENT_PATH *p = paths[i].Path;
        if (TgGpuDockTarget(adapter, p->VidPnTargetId)) {
            external_index = i;
        }
    }
    if (topo == PT_External) {
        PANEL_PATH *ext = &paths[external_index];
        *attached = true;
        *target_uid = ext->Path->VidPnTargetId;
        *source_id = ext->Path->VidPnSourceId;
        TgGpuRecordValue("ValidateTarget", (long)*target_uid);
        TgGpuRecordValue("ValidateExternal", 1);
        status = validate_external_modes(adapter, vidpn, ext, !inherited, mode_id, rotation);
    } else {
        PANEL_PATH *in = &paths[0];
        *attached = true;
        *target_uid = in->Path->VidPnTargetId;
        *source_id = in->Path->VidPnSourceId;
        TgGpuRecordValue("ValidateTarget", (long)*target_uid);
        TgGpuRecordValue("ValidateExternal", 0);
        status = validate_internal_modes(adapter, vidpn, in, !inherited);
        if (NT_SUCCESS(status) && rotation)
            *rotation = path_rotation(in->Path);
    }
    TgGpuRecordValue("ValidateResult", (long)status);
    release_all_paths(paths, count);
    return status;
}

/* Validate the path for one target in a possibly multi-path VidPn, using the
 * same rules as validate_commit() but without requiring a single-path
 * topology. Returns attached=false when that target has no path. */
static NTSTATUS validate_target_path(TG_GPU_ADAPTER *adapter, D3DKMDT_HVIDPN vidpn,
    D3DDDI_VIDEO_PRESENT_TARGET_ID target, bool inherited, bool *attached,
    D3DKMDT_VIDPN_PRESENT_PATH_ROTATION *rotation, ULONG *mode_id,
    D3DDDI_VIDEO_PRESENT_SOURCE_ID *source_id)
{
    PANEL_PATH path = {0};
    BOOLEAN found = FALSE;
    *attached = false;
    *mode_id = 0;
    if (source_id)
        *source_id = 0;
    *rotation = D3DKMDT_VPPR_IDENTITY;
    if (!adapter)
        return STATUS_INVALID_PARAMETER;
    NTSTATUS status = acquire_target_path(adapter, vidpn, target, &path, &found);
    if (!NT_SUCCESS(status))
        return status;
    if (!found)
        return STATUS_SUCCESS;
    *attached = true;
    if (source_id)
        *source_id = path.Path->VidPnSourceId;
    const BOOLEAN external = TgGpuDockTarget(adapter, target);
    if (!supported_path(adapter, path.Path)) {
        status = STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    } else if (external) {
        /* 39.7: external target validation is target/mode-centric; a source0
         * pinned to the internal native mode is allowed (shared-source form).
         * SetTimings may carry an unpinned target mode (mode_id=0 falls back to
         * the preferred dock mode in TgGpuDockSetTarget). */
        status = validate_external_modes(adapter, vidpn, &path, FALSE, mode_id, rotation);
    } else {
        enum panel_mode_state source, target_mode;
        status = pinned_source(path.VidPn, vidpn, path.Path->VidPnSourceId, FALSE, &source);
        if (NT_SUCCESS(status))
            status = pinned_target(path.VidPn, vidpn, target, FALSE, &target_mode);
        if (NT_SUCCESS(status) && (source == PanelModeUnsupported ||
            target_mode == PanelModeUnsupported ||
            (source != PanelModeUnpinned && target_mode != PanelModeUnpinned && source != target_mode) ||
            (!inherited && (source == PanelModeUnpinned || target_mode == PanelModeUnpinned))))
            status = STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
        if (NT_SUCCESS(status)) {
            *rotation = path_rotation(path.Path);
            *mode_id = 0;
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
    TgGpuRecordValue("CommitPoweredOff",(long)args->Flags.PathPoweredOff);
    InterlockedExchange(&adapter->Dock.CommitSeen,1);
    TgGpuRecordValue("CommitSeen",1);
    bool attached;
    ULONG target,mode,source;
    D3DKMDT_VIDPN_PRESENT_PATH_ROTATION rotation;
    NTSTATUS status = validate_commit(adapter, args->hFunctionalVidPn, false, &attached, &rotation,&target,&mode,&source);
    InterlockedExchange(&adapter->Dock.ValidateSeen,1);
    adapter->Dock.ValidateResultLast=status;
    TgGpuRecordValue("ValidateSeen",1);
    TgGpuRecordValue("ValidateResultLast",(long)status);
    if (!NT_SUCCESS(status))
        return status;
    /* DSI timings do not rotate. SetVidPnSourceAddress programs the bound
     * primary's dimensions/pitch/orientation atomically, before or after this
     * modeset. Never reinterpret a previous primary using the new path angle. */
    status = TgGpuDockSetTarget(adapter,target,mode,attached && !args->Flags.PathPoweredOff,source);
    if (NT_SUCCESS(status))
        adapter->Panel.PathRotation = rotation;
    return status;
}

enum { TgGpuLinkConfigurationFailed = 13 };
static void fill_timing_result(DXGK_SET_TIMING_PATH_INFO *path, NTSTATUS status)
{
    path->OutputFlags = 0;
    path->TargetState = (DXGK_CONNECTION_CHANGE){
        .ConnectionChangeId = (ULONGLONG)InterlockedIncrement64(&timing_change_id),
        .TargetId = path->VidPnTargetId,
        .ConnectionStatus = NT_SUCCESS(status) ? TgGpuLinkConfigurationSucceeded
                                               : TgGpuLinkConfigurationFailed,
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
    InterlockedExchange(&adapter->Dock.SetTimingsSeen,1);
    TgGpuRecordValue("SetTimingsSeen",1);
    TgGpuRecordValue("set_timings", 1);
    TgGpuRecordValue("SetTimingsPathCount", (long)args->PathCount);
    if (!args->PathCount)
        return STATUS_SUCCESS;

    /* F1: an internal<->external switch is a two-path SetTimings: the old path
     * is deactivated and the new path activated. Only one active path is
     * legal (one source), all inactive paths are deactivated first, and every
     * path gets a complete result record. */
    ULONG active_count = 0, active_target = 0, active_source = 0;
    TgGpuRecordValue("SetTimingsSrc0", args->PathCount ? (long)(TgGpuDockTarget(adapter,args->pSetTimingPathInfo[0].VidPnTargetId)?1u:0u) : -1);
    TgGpuRecordValue("SetTimingsSrc1", args->PathCount > 1 ? (long)(TgGpuDockTarget(adapter,args->pSetTimingPathInfo[1].VidPnTargetId)?1u:0u) : -1);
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
            active_source = TgGpuDockTarget(adapter,p->VidPnTargetId)?1u:0u;
            if (active_count > 1)
                return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
        }
    }
    TgGpuRecordValue("SetTimingsActiveCount", (long)active_count);
    TgGpuRecordValue("SetTimingsActiveTarget", (long)active_target);
    TgGpuRecordValue("SetTimingsActiveSource", (long)active_source);

    NTSTATUS status = STATUS_SUCCESS;
    /* Deactivate every inactive path before activating the new one. */
    for (ULONG i = 0; i < args->PathCount && NT_SUCCESS(status); ++i) {
        DXGK_SET_TIMING_PATH_INFO *p = &args->pSetTimingPathInfo[i];
        if (p->Input.Active)
            continue;
        status = TgGpuDockSetTarget(adapter, p->VidPnTargetId, 0, FALSE, 0);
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
            D3DDDI_VIDEO_PRESENT_SOURCE_ID source = 0;
            status = validate_target_path(adapter, args->hFunctionalVidPn, p->VidPnTargetId,
                p->Input.PreserveInherited != 0, &attached, &rotation, &mode, &source);
            if (NT_SUCCESS(status) && !attached && !p->Input.PreserveInherited)
                status = STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
            if (NT_SUCCESS(status) && !attached && TgGpuDockTarget(adapter, p->VidPnTargetId))
                status = STATUS_NOT_SUPPORTED;
            if (NT_SUCCESS(status)) {
                TgGpuRecordValue("SetTimingsActiveSource", (long)source);
                status = TgGpuDockSetTarget(adapter, p->VidPnTargetId, mode, TRUE, (ULONG)source);
                if (NT_SUCCESS(status) && attached)
                    adapter->Panel.PathRotation = rotation;
            }
        }
    }
    for (ULONG i = 0; i < args->PathCount; ++i)
        fill_timing_result(&args->pSetTimingPathInfo[i], status);
    return status;
}

static NTSTATUS source_visibility_impl(HANDLE context,
    const DXGKARG_SETVIDPNSOURCEVISIBILITY *args)
{
    PAGED_CODE();
    if (!context || !args)
        return STATUS_INVALID_PARAMETER;
    if (args->VidPnSourceId != 0 && args->VidPnSourceId != 1)
        return STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_SOURCE;
    return TgGpuDockSetVisibility(context, args->VidPnSourceId, args->Visible);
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
    TgGpuRecordValue(#name,(long)status); \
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
