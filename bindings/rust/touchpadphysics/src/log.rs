use core::fmt;
use core::mem::MaybeUninit;
use std::ffi::CString;

use touchpadphysics_sys as sys;

use crate::inline_buf::InlineBuf;
use crate::{ContactFlags, ScrollStopReason};

pub const LOG_RING_CAPACITY: usize = sys::TPP_LOG_RING_CAPACITY;

macro_rules! c_str_enum {
    (
        $(#[$meta:meta])*
        $vis:vis enum $name:ident {
            $(
                $(#[$vmeta:meta])*
                $variant:ident = $cval:path => $label:literal
            ),+ $(,)?
        }
    ) => {
        $(#[$meta])*
        #[repr(u32)]
        $vis enum $name {
            $(
                $(#[$vmeta])*
                $variant = $cval,
            )+
        }

        impl $name {
            fn from_raw(v: u32) -> Option<Self> {
                match v {
                    $($cval => Some(Self::$variant),)+
                    _ => None,
                }
            }

            pub const fn as_str(self) -> &'static str {
                match self {
                    $(Self::$variant => $label,)+
                }
            }
        }

        impl fmt::Display for $name {
            fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
                f.write_str(self.as_str())
            }
        }
    };
}

c_str_enum! {
    /// Severity threshold for pull-based diagnostic logging.
    #[derive(Debug, Copy, Clone, PartialEq, Eq, PartialOrd, Ord, Default)]
    pub enum LogLevel {
        #[default]
        Off = sys::TPP_LOG_OFF => "OFF",
        Error = sys::TPP_LOG_ERROR => "ERROR",
        Warn = sys::TPP_LOG_WARN => "WARN",
        Info = sys::TPP_LOG_INFO => "INFO",
        Debug = sys::TPP_LOG_DEBUG => "DEBUG",
        Trace = sys::TPP_LOG_TRACE => "TRACE",
    }
}

c_str_enum! {
    /// Single originating subsystem on an emitted [`LogRecord`].
    #[non_exhaustive]
    #[derive(Debug, Copy, Clone, PartialEq, Eq)]
    pub enum LogSubsystem {
        Engine = sys::TPP_LOG_SUBSYS_ENGINE => "engine",
        Contacts = sys::TPP_LOG_SUBSYS_CONTACTS => "contacts",
        Scroll = sys::TPP_LOG_SUBSYS_SCROLL => "scroll",
        Tap = sys::TPP_LOG_SUBSYS_TAP => "tap",
        Gesture = sys::TPP_LOG_SUBSYS_GESTURE => "gesture",
        Assist = sys::TPP_LOG_SUBSYS_ASSIST => "assist",
    }
}

impl LogSubsystem {
    /// Returns the canonical `tracing` target string (for example `"libtouchpadphysics::tap"`).
    pub const fn tracing_target(self) -> &'static str {
        match self {
            Self::Engine => "libtouchpadphysics::engine",
            Self::Contacts => "libtouchpadphysics::contacts",
            Self::Scroll => "libtouchpadphysics::scroll",
            Self::Tap => "libtouchpadphysics::tap",
            Self::Gesture => "libtouchpadphysics::gesture",
            Self::Assist => "libtouchpadphysics::assist",
        }
    }

    /// Converts this single subsystem into a [`LogSubsystems`] bitmask.
    pub const fn bit(self) -> LogSubsystems {
        LogSubsystems::from_bits(self as u32)
    }
}

bitflags_u32! {
    /// Bitmask of subsystems enabled for pull-based diagnostic logging.
    pub struct LogSubsystems {
        const ALL = sys::TPP_LOG_SUBSYS_ALL;
        pub const ENGINE = sys::TPP_LOG_SUBSYS_ENGINE;
        pub const CONTACTS = sys::TPP_LOG_SUBSYS_CONTACTS;
        pub const SCROLL = sys::TPP_LOG_SUBSYS_SCROLL;
        pub const TAP = sys::TPP_LOG_SUBSYS_TAP;
        pub const GESTURE = sys::TPP_LOG_SUBSYS_GESTURE;
        pub const ASSIST = sys::TPP_LOG_SUBSYS_ASSIST;
    }
}

/// Per-subsystem diagnostic log severity filter backed by C11 `tpp_log_filter_t`.
///
/// Defaults to [`LogLevel::Warn`] across all subsystems.
#[repr(transparent)]
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub struct LogFilter(sys::tpp_log_filter_t);

impl Default for LogFilter {
    fn default() -> Self {
        let mut raw = MaybeUninit::<sys::tpp_log_filter_t>::uninit();
        unsafe {
            sys::tpp_log_filter_default(raw.as_mut_ptr());
            Self(raw.assume_init())
        }
    }
}

impl LogFilter {
    pub fn uniform(level: LogLevel) -> Self {
        let mut raw = MaybeUninit::<sys::tpp_log_filter_t>::uninit();
        unsafe {
            sys::tpp_log_filter_uniform(level as u32, raw.as_mut_ptr());
            Self(raw.assume_init())
        }
    }

    /// Parses a per-subsystem filter specification such as `"warn,tap=debug,assist=off"`.
    ///
    /// Returns [`LogFilter::default`] (`Warn`) when `raw` is `None`, empty, unparseable, or
    /// contains an interior NUL byte.
    pub fn parse(raw: Option<&str>) -> Self {
        let Some(spec) = raw else {
            return Self::default();
        };
        let Ok(c_spec) = CString::new(spec) else {
            return Self::default();
        };
        let mut out = MaybeUninit::<sys::tpp_log_filter_t>::uninit();
        unsafe {
            sys::tpp_log_filter_parse(c_spec.as_ptr(), out.as_mut_ptr());
            Self(out.assume_init())
        }
    }

    pub fn level_for(&self, subsystem: LogSubsystem) -> LogLevel {
        let raw = unsafe { sys::tpp_log_filter_level_for(&self.0, subsystem as u32) };
        LogLevel::from_raw(raw).unwrap_or(LogLevel::Off)
    }

    /// Returns `(max_level, enabled_subsystems)` to configure the C engine or Linux device.
    pub fn c_filter(&self) -> (LogLevel, LogSubsystems) {
        self.effective_with_floor(LogLevel::Off)
    }

    /// Returns the effective C filter combining this filter with an optional trace floor.
    /// When `trace_enabled` is true, raises the C filter to at least `(Debug, ALL)`.
    pub fn effective_c_filter(&self, trace_enabled: bool) -> (LogLevel, LogSubsystems) {
        self.effective_with_floor(if trace_enabled {
            LogLevel::Debug
        } else {
            LogLevel::Off
        })
    }

    fn effective_with_floor(&self, min_level: LogLevel) -> (LogLevel, LogSubsystems) {
        let mut level_raw = 0u32;
        let mut mask_raw = 0u32;
        unsafe {
            sys::tpp_log_filter_effective(
                &self.0,
                min_level as u32,
                &mut level_raw,
                &mut mask_raw,
            );
        }
        (
            LogLevel::from_raw(level_raw).unwrap_or(LogLevel::Off),
            LogSubsystems::from_bits(mask_raw),
        )
    }

    pub fn is_enabled(&self) -> bool {
        self.c_filter().0 != LogLevel::Off
    }

    pub fn allows(&self, rec: &LogRecord) -> bool {
        unsafe { sys::tpp_log_filter_allows(&self.0, rec.level as u32, rec.subsystem as u32) }
    }
}

c_str_enum! {
    /// Reason a contact was locked as palm or suppressed as a resting thumb.
    #[non_exhaustive]
    #[derive(Debug, Copy, Clone, PartialEq, Eq)]
    pub enum PalmLogReason {
        Edge = sys::TPP_LOG_PALM_REASON_EDGE => "edge",
        Size = sys::TPP_LOG_PALM_REASON_SIZE => "size",
        Ellipse = sys::TPP_LOG_PALM_REASON_ELLIPSE => "ellipse",
        Pressure = sys::TPP_LOG_PALM_REASON_PRESSURE => "pressure",
        FwPalm = sys::TPP_LOG_PALM_REASON_FW_PALM => "fw_palm",
        ThumbResting = sys::TPP_LOG_PALM_REASON_THUMB_RESTING => "thumb_resting",
        ThumbSoftbutton = sys::TPP_LOG_PALM_REASON_THUMB_SOFTBUTTON => "thumb_softbutton",
    }
}

c_str_enum! {
    /// Reason a previously suppressed edge-palm or thumb contact promoted back to active.
    #[non_exhaustive]
    #[derive(Debug, Copy, Clone, PartialEq, Eq)]
    pub enum ContactPromoteReason {
        EdgeEscaped = sys::TPP_LOG_PROMOTE_EDGE_ESCAPED => "edge_escaped",
        EdgePaired = sys::TPP_LOG_PROMOTE_EDGE_PAIRED => "edge_paired",
        ThumbCleared = sys::TPP_LOG_PROMOTE_THUMB_CLEARED => "thumb_cleared",
    }
}

c_str_enum! {
    /// Path by which a tap click committed in [`LogPayload::TapCommitted`].
    #[non_exhaustive]
    #[derive(Debug, Copy, Clone, PartialEq, Eq)]
    pub enum TapCommitPath {
        Immediate = sys::TPP_LOG_TAP_COMMIT_IMMEDIATE => "immediate",
        EarlyRelease = sys::TPP_LOG_TAP_COMMIT_EARLY_RELEASE => "early_release",
        VerifyTimeout = sys::TPP_LOG_TAP_COMMIT_VERIFY_TIMEOUT => "verify_timeout",
        TappedTimeout = sys::TPP_LOG_TAP_COMMIT_TAPPED_TIMEOUT => "tapped_timeout",
        Flushed = sys::TPP_LOG_TAP_COMMIT_FLUSHED => "flushed",
    }
}

c_str_enum! {
    /// Reason a pending tap or tap-drag was cancelled.
    #[non_exhaustive]
    #[derive(Debug, Copy, Clone, PartialEq, Eq)]
    pub enum TapCancelReason {
        Palm = sys::TPP_LOG_TAP_CANCEL_PALM => "palm",
        AsyncPalm = sys::TPP_LOG_TAP_CANCEL_ASYNC_PALM => "async_palm",
        Move = sys::TPP_LOG_TAP_CANCEL_MOVE => "move",
        Duration = sys::TPP_LOG_TAP_CANCEL_DURATION => "duration",
        Momentum = sys::TPP_LOG_TAP_CANCEL_MOMENTUM => "momentum",
        Scroll = sys::TPP_LOG_TAP_CANCEL_SCROLL => "scroll",
        Pinch = sys::TPP_LOG_TAP_CANCEL_PINCH => "pinch",
        Button = sys::TPP_LOG_TAP_CANCEL_BUTTON => "button",
        Config = sys::TPP_LOG_TAP_CANCEL_CONFIG => "config",
    }
}

c_str_enum! {
    /// Top-level interaction mode reported in [`LogPayload::ModeChanged`].
    #[non_exhaustive]
    #[derive(Debug, Copy, Clone, PartialEq, Eq)]
    pub enum LogMode {
        Idle = sys::TPP_LOG_MODE_IDLE => "IDLE",
        Pointer = sys::TPP_LOG_MODE_POINTER => "POINTER",
        TwoFinger = sys::TPP_LOG_MODE_TWO_FINGER => "TWO_FINGER",
        EdgeScroll = sys::TPP_LOG_MODE_EDGE_SCROLL => "EDGE_SCROLL",
        Gesture = sys::TPP_LOG_MODE_GESTURE => "GESTURE",
        MultifingerDrag = sys::TPP_LOG_MODE_MULTIFINGER_DRAG => "MULTIFINGER_DRAG",
    }
}

c_str_enum! {
    /// Multi-finger drag state reported in [`LogPayload::MultifingerDragState`].
    #[non_exhaustive]
    #[derive(Debug, Copy, Clone, PartialEq, Eq)]
    pub enum LogMultifingerDragState {
        Idle = sys::TPP_LOG_MF_DRAG_IDLE => "IDLE",
        LockedOut = sys::TPP_LOG_MF_DRAG_LOCKED_OUT => "LOCKED_OUT",
        Armed = sys::TPP_LOG_MF_DRAG_ARMED => "ARMED",
        Active = sys::TPP_LOG_MF_DRAG_ACTIVE => "ACTIVE",
        LiftDebounce = sys::TPP_LOG_MF_DRAG_LIFT_DEBOUNCE => "LIFT_DEBOUNCE",
        WaitRelease = sys::TPP_LOG_MF_DRAG_WAIT_RELEASE => "WAIT_RELEASE",
        WaitResume = sys::TPP_LOG_MF_DRAG_WAIT_RESUME => "WAIT_RESUME",
    }
}

c_str_enum! {
    /// Hardware assist probe step that failed in [`LogPayload::AssistProbeFail`].
    #[non_exhaustive]
    #[derive(Debug, Copy, Clone, PartialEq, Eq)]
    pub enum AssistProbeStep {
        Open = sys::TPP_LOG_ASSIST_PROBE_OPEN => "open",
        Flock = sys::TPP_LOG_ASSIST_PROBE_FLOCK => "flock",
        RegRead = sys::TPP_LOG_ASSIST_PROBE_REG_READ => "reg_read",
        UnsupportedPart = sys::TPP_LOG_ASSIST_PROBE_UNSUPPORTED_PART => "unsupported_part",
        SramInit = sys::TPP_LOG_ASSIST_PROBE_SRAM_INIT => "sram_init",
        Eventfd = sys::TPP_LOG_ASSIST_PROBE_EVENTFD => "eventfd",
        Thread = sys::TPP_LOG_ASSIST_PROBE_THREAD => "thread",
        Alloc = sys::TPP_LOG_ASSIST_PROBE_ALLOC => "alloc",
    }
}

c_str_enum! {
    /// Hardware assist runtime error reason in [`LogPayload::AssistReadErr`].
    #[non_exhaustive]
    #[derive(Debug, Copy, Clone, PartialEq, Eq)]
    pub enum AssistErrorReason {
        FlockBusy = sys::TPP_LOG_ASSIST_ERR_FLOCK_BUSY => "flock_busy",
        IoctlFail = sys::TPP_LOG_ASSIST_ERR_IOCTL_FAIL => "ioctl_fail",
        UnpackFail = sys::TPP_LOG_ASSIST_ERR_UNPACK_FAIL => "unpack_fail",
        ImplausibleFrame = sys::TPP_LOG_ASSIST_ERR_IMPLAUSIBLE_FRAME => "implausible_frame",
        ResumeOpenFail = sys::TPP_LOG_ASSIST_ERR_RESUME_OPEN_FAIL => "resume_open_fail",
    }
}

/// Typed payload of a structured [`LogRecord`].
#[non_exhaustive]
#[derive(Debug, Copy, Clone, PartialEq)]
pub enum LogPayload {
    ConfigRejected,
    EventBatchOverflow {
        dropped_event_type: u32,
    },
    TelemetryWindowChanged {
        observed_tail_ns: u64,
        margin_ns: u64,
        verify_window_ns: u64,
        ceiling_ns: u64,
        failed_open: bool,
    },
    EngineReset,
    PalmLocked {
        reason: Option<PalmLogReason>,
        from_async_telemetry: bool,
        x_mm: f64,
        y_mm: f64,
        major_mm: f64,
        pressure: f64,
        flags: ContactFlags,
    },
    ThumbSuppressed {
        reason: Option<PalmLogReason>,
        x_mm: f64,
        y_mm: f64,
        major_mm: f64,
        pressure: f64,
        flags: ContactFlags,
    },
    PairSpanDropped {
        span_mm: f64,
        max_span_mm: f64,
        dropped_contact_id: i32,
        kept_contact_id: i32,
    },
    TelemetryCleared {
        age_ns: u64,
        major_mm: f32,
        minor_mm: f32,
        pressure: f32,
        x_mm: f32,
        y_mm: f32,
        flags: ContactFlags,
        has_tap_anchor: bool,
    },
    ContactPromoted {
        reason: Option<ContactPromoteReason>,
        x_mm: f64,
        y_mm: f64,
        flags: ContactFlags,
    },
    TapCancelled {
        reason: Option<TapCancelReason>,
        travel_mm: f64,
        duration_s: f64,
        fingers: u32,
    },
    TapVerifyWait {
        deadline_ns: u64,
        button_code: u32,
    },
    TapCommitted {
        commit_path: Option<TapCommitPath>,
        button_code: u32,
        fingers: u8,
        verified: bool,
        x_mm: f32,
        y_mm: f32,
        major_mm: f32,
        pressure: f32,
        travel_mm: f32,
        duration_s: f32,
        dt_since_key_s: Option<f32>,
        flags: ContactFlags,
    },
    DwtSuppressed {
        dt_since_key_s: f64,
    },
    ModeChanged {
        from: Option<LogMode>,
        to: Option<LogMode>,
        fingers: i32,
    },
    ScrollMomentumLaunch {
        vx_pt_s: f64,
        vy_pt_s: f64,
        speed_pt_s: f64,
    },
    ScrollMomentumCancel {
        reason: Option<ScrollStopReason>,
        vx_pt_s: f64,
        vy_pt_s: f64,
        speed_pt_s: f64,
    },
    PinchClassified {
        is_pinch: bool,
        span_delta_mm: f64,
        angle_deg: f64,
        centroid_mm: f64,
        rel_mm: f64,
    },
    MultifingerDragState {
        from: Option<LogMultifingerDragState>,
        to: Option<LogMultifingerDragState>,
        fingers: i32,
    },
    AssistProbeFail {
        step: Option<AssistProbeStep>,
        os_errno: i32,
        part_id: u32,
        rows: u32,
        cols: u32,
    },
    AssistReadOk {
        duration_ns: u64,
        rows_read: u32,
        n_targets: u32,
        n_blobs: u32,
        n_matched: u32,
    },
    AssistReadErr {
        reason: Option<AssistErrorReason>,
        os_errno: i32,
        duration_ns: u64,
        n_targets: u32,
        consecutive_errors: u32,
    },
    AssistBackoffChanged {
        in_backoff: bool,
        consecutive_errors: u32,
        backoff_ns: u64,
    },
    AssistReprobe {
        elapsed_ns: u64,
    },
    Unknown {
        kind: u32,
    },
}

impl LogPayload {
    /// Returns the canonical lowercase C `tpp_log_kind_name()` string for this payload kind.
    pub const fn kind_name(&self) -> &'static str {
        match self {
            Self::ConfigRejected => "config_rejected",
            Self::EventBatchOverflow { .. } => "event_batch_overflow",
            Self::TelemetryWindowChanged { .. } => "telemetry_window_changed",
            Self::EngineReset => "engine_reset",
            Self::PalmLocked { .. } => "palm_locked",
            Self::ThumbSuppressed { .. } => "thumb_suppressed",
            Self::PairSpanDropped { .. } => "pair_span_dropped",
            Self::TelemetryCleared { .. } => "telemetry_cleared",
            Self::ContactPromoted { .. } => "contact_promoted",
            Self::TapCancelled { .. } => "tap_cancelled",
            Self::TapVerifyWait { .. } => "tap_verify_wait",
            Self::TapCommitted { .. } => "tap_committed",
            Self::DwtSuppressed { .. } => "dwt_suppressed",
            Self::ModeChanged { .. } => "mode_changed",
            Self::ScrollMomentumLaunch { .. } => "scroll_momentum_launch",
            Self::ScrollMomentumCancel { .. } => "scroll_momentum_cancel",
            Self::PinchClassified { .. } => "pinch_classified",
            Self::MultifingerDragState { .. } => "multifinger_drag_state",
            Self::AssistProbeFail { .. } => "assist_probe_fail",
            Self::AssistReadOk { .. } => "assist_read_ok",
            Self::AssistReadErr { .. } => "assist_read_err",
            Self::AssistBackoffChanged { .. } => "assist_backoff_changed",
            Self::AssistReprobe { .. } => "assist_reprobe",
            Self::Unknown { .. } => "unknown",
        }
    }
}

/// One structured diagnostic record drained from [`crate::Engine`] or hardware assist.
#[non_exhaustive]
#[derive(Debug, Copy, Clone, PartialEq)]
pub struct LogRecord {
    /// Host `CLOCK_MONOTONIC` timestamp in nanoseconds, or `0` for instantaneous calls.
    pub t_ns: u64,
    pub level: LogLevel,
    pub subsystem: LogSubsystem,
    pub contact_id: Option<i32>,
    pub payload: LogPayload,
}

impl LogRecord {
    /// Decodes a raw C [`sys::tpp_log_record_t`]. Returns `None` when `kind == 0`, `level` is
    /// [`LogLevel::Off`] or unrecognized, or `subsystem` is unrecognized.
    ///
    /// # Safety
    /// The active union arm of `raw.data` matching `raw.kind` must be validly initialized (in
    /// particular any `bool` field in that arm must hold `0` or `1`, as produced by the C library).
    pub unsafe fn from_raw(raw: sys::tpp_log_record_t) -> Option<Self> {
        if raw.kind == 0 {
            return None;
        }
        let level = LogLevel::from_raw(raw.level)?;
        if level == LogLevel::Off {
            return None;
        }
        let subsystem = LogSubsystem::from_raw(raw.subsystem)?;
        let contact_id = if raw.contact_id == sys::TPP_LOG_CONTACT_ID_NONE {
            None
        } else {
            Some(raw.contact_id)
        };
        let payload = unsafe {
            match raw.kind {
                sys::TPP_LOG_CONFIG_REJECTED => LogPayload::ConfigRejected,
                sys::TPP_LOG_EVENT_BATCH_OVERFLOW => LogPayload::EventBatchOverflow {
                    dropped_event_type: raw.data.overflow.dropped_event_type,
                },
                sys::TPP_LOG_TELEMETRY_WINDOW_CHANGED => {
                    let tw = raw.data.telemetry_window;
                    LogPayload::TelemetryWindowChanged {
                        observed_tail_ns: tw.observed_tail_ns,
                        margin_ns: tw.margin_ns,
                        verify_window_ns: tw.verify_window_ns,
                        ceiling_ns: tw.ceiling_ns,
                        failed_open: tw.failed_open,
                    }
                }
                sys::TPP_LOG_ENGINE_RESET => LogPayload::EngineReset,
                sys::TPP_LOG_PALM_LOCKED => {
                    let p = raw.data.palm;
                    LogPayload::PalmLocked {
                        reason: PalmLogReason::from_raw(p.reason as u32),
                        from_async_telemetry: p.from_async_telemetry,
                        x_mm: p.x_mm,
                        y_mm: p.y_mm,
                        major_mm: p.major_mm,
                        pressure: p.pressure,
                        flags: ContactFlags::from_bits(p.flags),
                    }
                }
                sys::TPP_LOG_THUMB_SUPPRESSED => {
                    let p = raw.data.palm;
                    LogPayload::ThumbSuppressed {
                        reason: PalmLogReason::from_raw(p.reason as u32),
                        x_mm: p.x_mm,
                        y_mm: p.y_mm,
                        major_mm: p.major_mm,
                        pressure: p.pressure,
                        flags: ContactFlags::from_bits(p.flags),
                    }
                }
                sys::TPP_LOG_PAIR_SPAN_DROPPED => {
                    let ps = raw.data.pair_span;
                    LogPayload::PairSpanDropped {
                        span_mm: ps.span_mm,
                        max_span_mm: ps.max_span_mm,
                        dropped_contact_id: ps.dropped_contact_id,
                        kept_contact_id: ps.kept_contact_id,
                    }
                }
                sys::TPP_LOG_TELEMETRY_CLEARED => {
                    let tc = raw.data.telemetry_cleared;
                    LogPayload::TelemetryCleared {
                        age_ns: tc.age_ns,
                        major_mm: tc.major_mm,
                        minor_mm: tc.minor_mm,
                        pressure: tc.pressure,
                        x_mm: tc.x_mm,
                        y_mm: tc.y_mm,
                        flags: ContactFlags::from_bits(tc.flags),
                        has_tap_anchor: tc.has_tap_anchor,
                    }
                }
                sys::TPP_LOG_CONTACT_PROMOTED => {
                    let cp = raw.data.contact_promoted;
                    LogPayload::ContactPromoted {
                        reason: ContactPromoteReason::from_raw(cp.reason),
                        x_mm: cp.x_mm,
                        y_mm: cp.y_mm,
                        flags: ContactFlags::from_bits(cp.flags),
                    }
                }
                sys::TPP_LOG_TAP_CANCELLED => {
                    let tc = raw.data.tap_cancel;
                    LogPayload::TapCancelled {
                        reason: TapCancelReason::from_raw(tc.reason),
                        travel_mm: tc.travel_mm,
                        duration_s: tc.duration_s,
                        fingers: tc.fingers,
                    }
                }
                sys::TPP_LOG_TAP_VERIFY_WAIT => {
                    let tv = raw.data.tap_verify;
                    LogPayload::TapVerifyWait {
                        deadline_ns: tv.deadline_ns,
                        button_code: tv.button_code,
                    }
                }
                sys::TPP_LOG_TAP_COMMITTED => {
                    let tc = raw.data.tap_commit;
                    LogPayload::TapCommitted {
                        commit_path: TapCommitPath::from_raw(tc.commit_path as u32),
                        button_code: tc.button_code,
                        fingers: tc.fingers,
                        verified: tc.verified,
                        x_mm: tc.x_mm,
                        y_mm: tc.y_mm,
                        major_mm: tc.major_mm,
                        pressure: tc.pressure,
                        travel_mm: tc.travel_mm,
                        duration_s: tc.duration_s,
                        dt_since_key_s: tc.has_last_key.then_some(tc.dt_since_key_s),
                        flags: ContactFlags::from_bits(tc.flags),
                    }
                }
                sys::TPP_LOG_DWT_SUPPRESSED => LogPayload::DwtSuppressed {
                    dt_since_key_s: raw.data.dwt.dt_since_key_s,
                },
                sys::TPP_LOG_MODE_CHANGED => {
                    let sc = raw.data.state_change;
                    LogPayload::ModeChanged {
                        from: LogMode::from_raw(sc.from_state),
                        to: LogMode::from_raw(sc.to_state),
                        fingers: sc.fingers,
                    }
                }
                sys::TPP_LOG_SCROLL_MOMENTUM_LAUNCH => {
                    let m = raw.data.momentum;
                    LogPayload::ScrollMomentumLaunch {
                        vx_pt_s: m.vx_pt_s,
                        vy_pt_s: m.vy_pt_s,
                        speed_pt_s: m.speed_pt_s,
                    }
                }
                sys::TPP_LOG_SCROLL_MOMENTUM_CANCEL => {
                    let m = raw.data.momentum;
                    LogPayload::ScrollMomentumCancel {
                        reason: ScrollStopReason::try_from_raw(m.reason),
                        vx_pt_s: m.vx_pt_s,
                        vy_pt_s: m.vy_pt_s,
                        speed_pt_s: m.speed_pt_s,
                    }
                }
                sys::TPP_LOG_PINCH_CLASSIFIED => {
                    let pc = raw.data.pinch;
                    LogPayload::PinchClassified {
                        is_pinch: pc.is_pinch,
                        span_delta_mm: pc.span_delta_mm,
                        angle_deg: pc.angle_deg,
                        centroid_mm: pc.centroid_mm,
                        rel_mm: pc.rel_mm,
                    }
                }
                sys::TPP_LOG_MULTIFINGER_DRAG_STATE => {
                    let sc = raw.data.state_change;
                    LogPayload::MultifingerDragState {
                        from: LogMultifingerDragState::from_raw(sc.from_state),
                        to: LogMultifingerDragState::from_raw(sc.to_state),
                        fingers: sc.fingers,
                    }
                }
                sys::TPP_LOG_ASSIST_PROBE_FAIL => {
                    let ap = raw.data.assist_probe;
                    LogPayload::AssistProbeFail {
                        step: AssistProbeStep::from_raw(ap.step),
                        os_errno: ap.os_errno,
                        part_id: ap.part_id,
                        rows: ap.rows,
                        cols: ap.cols,
                    }
                }
                sys::TPP_LOG_ASSIST_READ_OK => {
                    let ar = raw.data.assist_read;
                    LogPayload::AssistReadOk {
                        duration_ns: ar.duration_ns,
                        rows_read: ar.rows_read,
                        n_targets: ar.n_targets,
                        n_blobs: ar.n_blobs,
                        n_matched: ar.n_matched,
                    }
                }
                sys::TPP_LOG_ASSIST_READ_ERR => {
                    let ar = raw.data.assist_read;
                    LogPayload::AssistReadErr {
                        reason: AssistErrorReason::from_raw(ar.reason),
                        os_errno: ar.os_errno,
                        duration_ns: ar.duration_ns,
                        n_targets: ar.n_targets,
                        consecutive_errors: ar.consecutive_errors,
                    }
                }
                sys::TPP_LOG_ASSIST_BACKOFF_CHANGED => {
                    let ab = raw.data.assist_backoff;
                    LogPayload::AssistBackoffChanged {
                        in_backoff: ab.in_backoff,
                        consecutive_errors: ab.consecutive_errors,
                        backoff_ns: ab.backoff_ns,
                    }
                }
                sys::TPP_LOG_ASSIST_REPROBE => LogPayload::AssistReprobe {
                    elapsed_ns: raw.data.assist_reprobe.elapsed_ns,
                },
                other => LogPayload::Unknown { kind: other },
            }
        };

        Some(Self {
            t_ns: raw.t_ns,
            level,
            subsystem,
            contact_id,
            payload,
        })
    }

    /// Encodes this log record into a raw C [`sys::tpp_log_record_t`].
    pub fn to_raw(&self) -> sys::tpp_log_record_t {
        let mut raw = sys::tpp_log_record_t {
            t_ns: self.t_ns,
            level: self.level as u32,
            subsystem: self.subsystem as u32,
            kind: 0,
            contact_id: self.contact_id.unwrap_or(sys::TPP_LOG_CONTACT_ID_NONE),
            data: sys::tpp_log_data_t { raw: [0; 40] },
        };
        match self.payload {
            LogPayload::ConfigRejected => {
                raw.kind = sys::TPP_LOG_CONFIG_REJECTED;
            }
            LogPayload::EventBatchOverflow { dropped_event_type } => {
                raw.kind = sys::TPP_LOG_EVENT_BATCH_OVERFLOW;
                raw.data = sys::tpp_log_data_t {
                    overflow: sys::tpp_log_engine_overflow_t {
                        dropped_event_type,
                        reserved: 0,
                    },
                };
            }
            LogPayload::TelemetryWindowChanged {
                observed_tail_ns,
                margin_ns,
                verify_window_ns,
                ceiling_ns,
                failed_open,
            } => {
                raw.kind = sys::TPP_LOG_TELEMETRY_WINDOW_CHANGED;
                raw.data = sys::tpp_log_data_t {
                    telemetry_window: sys::tpp_log_telemetry_window_t {
                        observed_tail_ns,
                        margin_ns,
                        verify_window_ns,
                        ceiling_ns,
                        failed_open,
                        reserved: [0; 7],
                    },
                };
            }
            LogPayload::EngineReset => {
                raw.kind = sys::TPP_LOG_ENGINE_RESET;
            }
            LogPayload::PalmLocked {
                reason,
                from_async_telemetry,
                x_mm,
                y_mm,
                major_mm,
                pressure,
                flags,
            } => {
                raw.kind = sys::TPP_LOG_PALM_LOCKED;
                raw.data = sys::tpp_log_data_t {
                    palm: sys::tpp_log_palm_t {
                        x_mm,
                        y_mm,
                        major_mm,
                        pressure,
                        flags: flags.bits(),
                        reason: reason.map_or(0, |r| r as u16),
                        from_async_telemetry,
                        reserved: 0,
                    },
                };
            }
            LogPayload::ThumbSuppressed {
                reason,
                x_mm,
                y_mm,
                major_mm,
                pressure,
                flags,
            } => {
                raw.kind = sys::TPP_LOG_THUMB_SUPPRESSED;
                raw.data = sys::tpp_log_data_t {
                    palm: sys::tpp_log_palm_t {
                        x_mm,
                        y_mm,
                        major_mm,
                        pressure,
                        flags: flags.bits(),
                        reason: reason.map_or(0, |r| r as u16),
                        from_async_telemetry: false,
                        reserved: 0,
                    },
                };
            }
            LogPayload::PairSpanDropped {
                span_mm,
                max_span_mm,
                dropped_contact_id,
                kept_contact_id,
            } => {
                raw.kind = sys::TPP_LOG_PAIR_SPAN_DROPPED;
                raw.data = sys::tpp_log_data_t {
                    pair_span: sys::tpp_log_pair_span_t {
                        span_mm,
                        max_span_mm,
                        dropped_contact_id,
                        kept_contact_id,
                    },
                };
            }
            LogPayload::TelemetryCleared {
                age_ns,
                major_mm,
                minor_mm,
                pressure,
                x_mm,
                y_mm,
                flags,
                has_tap_anchor,
            } => {
                raw.kind = sys::TPP_LOG_TELEMETRY_CLEARED;
                raw.data = sys::tpp_log_data_t {
                    telemetry_cleared: sys::tpp_log_telemetry_cleared_t {
                        age_ns,
                        major_mm,
                        minor_mm,
                        pressure,
                        x_mm,
                        y_mm,
                        flags: flags.bits(),
                        has_tap_anchor,
                        reserved: [0; 7],
                    },
                };
            }
            LogPayload::ContactPromoted {
                reason,
                x_mm,
                y_mm,
                flags,
            } => {
                raw.kind = sys::TPP_LOG_CONTACT_PROMOTED;
                raw.data = sys::tpp_log_data_t {
                    contact_promoted: sys::tpp_log_contact_promoted_t {
                        x_mm,
                        y_mm,
                        reason: reason.map_or(0, |r| r as u32),
                        flags: flags.bits(),
                    },
                };
            }
            LogPayload::TapCancelled {
                reason,
                travel_mm,
                duration_s,
                fingers,
            } => {
                raw.kind = sys::TPP_LOG_TAP_CANCELLED;
                raw.data = sys::tpp_log_data_t {
                    tap_cancel: sys::tpp_log_tap_cancel_t {
                        travel_mm,
                        duration_s,
                        reason: reason.map_or(0, |r| r as u32),
                        fingers,
                    },
                };
            }
            LogPayload::TapVerifyWait {
                deadline_ns,
                button_code,
            } => {
                raw.kind = sys::TPP_LOG_TAP_VERIFY_WAIT;
                raw.data = sys::tpp_log_data_t {
                    tap_verify: sys::tpp_log_tap_verify_t {
                        deadline_ns,
                        button_code,
                        reserved: 0,
                    },
                };
            }
            LogPayload::TapCommitted {
                commit_path,
                button_code,
                fingers,
                verified,
                x_mm,
                y_mm,
                major_mm,
                pressure,
                travel_mm,
                duration_s,
                dt_since_key_s,
                flags,
            } => {
                raw.kind = sys::TPP_LOG_TAP_COMMITTED;
                raw.data = sys::tpp_log_data_t {
                    tap_commit: sys::tpp_log_tap_commit_t {
                        x_mm,
                        y_mm,
                        major_mm,
                        pressure,
                        travel_mm,
                        duration_s,
                        dt_since_key_s: dt_since_key_s.unwrap_or(0.0),
                        flags: flags.bits(),
                        button_code,
                        commit_path: commit_path.map_or(0, |p| p as u8),
                        fingers,
                        verified,
                        has_last_key: dt_since_key_s.is_some(),
                    },
                };
            }
            LogPayload::DwtSuppressed { dt_since_key_s } => {
                raw.kind = sys::TPP_LOG_DWT_SUPPRESSED;
                raw.data = sys::tpp_log_data_t {
                    dwt: sys::tpp_log_dwt_t { dt_since_key_s },
                };
            }
            LogPayload::ModeChanged { from, to, fingers } => {
                raw.kind = sys::TPP_LOG_MODE_CHANGED;
                raw.data = sys::tpp_log_data_t {
                    state_change: sys::tpp_log_state_change_t {
                        from_state: from.map_or(0, |m| m as u32),
                        to_state: to.map_or(0, |m| m as u32),
                        fingers,
                        reserved: 0,
                    },
                };
            }
            LogPayload::ScrollMomentumLaunch {
                vx_pt_s,
                vy_pt_s,
                speed_pt_s,
            } => {
                raw.kind = sys::TPP_LOG_SCROLL_MOMENTUM_LAUNCH;
                raw.data = sys::tpp_log_data_t {
                    momentum: sys::tpp_log_momentum_t {
                        vx_pt_s,
                        vy_pt_s,
                        speed_pt_s,
                        reason: 0,
                        reserved: 0,
                    },
                };
            }
            LogPayload::ScrollMomentumCancel {
                reason,
                vx_pt_s,
                vy_pt_s,
                speed_pt_s,
            } => {
                raw.kind = sys::TPP_LOG_SCROLL_MOMENTUM_CANCEL;
                raw.data = sys::tpp_log_data_t {
                    momentum: sys::tpp_log_momentum_t {
                        vx_pt_s,
                        vy_pt_s,
                        speed_pt_s,
                        reason: reason.map_or(u32::MAX, |r| r as u32),
                        reserved: 0,
                    },
                };
            }
            LogPayload::PinchClassified {
                is_pinch,
                span_delta_mm,
                angle_deg,
                centroid_mm,
                rel_mm,
            } => {
                raw.kind = sys::TPP_LOG_PINCH_CLASSIFIED;
                raw.data = sys::tpp_log_data_t {
                    pinch: sys::tpp_log_pinch_t {
                        span_delta_mm,
                        angle_deg,
                        centroid_mm,
                        rel_mm,
                        is_pinch,
                        reserved: [0; 7],
                    },
                };
            }
            LogPayload::MultifingerDragState { from, to, fingers } => {
                raw.kind = sys::TPP_LOG_MULTIFINGER_DRAG_STATE;
                raw.data = sys::tpp_log_data_t {
                    state_change: sys::tpp_log_state_change_t {
                        from_state: from.map_or(0, |s| s as u32),
                        to_state: to.map_or(0, |s| s as u32),
                        fingers,
                        reserved: 0,
                    },
                };
            }
            LogPayload::AssistProbeFail {
                step,
                os_errno,
                part_id,
                rows,
                cols,
            } => {
                raw.kind = sys::TPP_LOG_ASSIST_PROBE_FAIL;
                raw.data = sys::tpp_log_data_t {
                    assist_probe: sys::tpp_log_assist_probe_t {
                        step: step.map_or(0, |s| s as u32),
                        os_errno,
                        part_id,
                        rows,
                        cols,
                        reserved: 0,
                    },
                };
            }
            LogPayload::AssistReadOk {
                duration_ns,
                rows_read,
                n_targets,
                n_blobs,
                n_matched,
            } => {
                raw.kind = sys::TPP_LOG_ASSIST_READ_OK;
                raw.data = sys::tpp_log_data_t {
                    assist_read: sys::tpp_log_assist_read_t {
                        duration_ns,
                        reason: 0,
                        os_errno: 0,
                        rows_read,
                        n_blobs,
                        n_matched,
                        consecutive_errors: 0,
                        n_targets,
                        reserved: 0,
                    },
                };
            }
            LogPayload::AssistReadErr {
                reason,
                os_errno,
                duration_ns,
                n_targets,
                consecutive_errors,
            } => {
                raw.kind = sys::TPP_LOG_ASSIST_READ_ERR;
                raw.data = sys::tpp_log_data_t {
                    assist_read: sys::tpp_log_assist_read_t {
                        duration_ns,
                        reason: reason.map_or(0, |r| r as u32),
                        os_errno,
                        rows_read: 0,
                        n_blobs: 0,
                        n_matched: 0,
                        consecutive_errors,
                        n_targets,
                        reserved: 0,
                    },
                };
            }
            LogPayload::AssistBackoffChanged {
                in_backoff,
                consecutive_errors,
                backoff_ns,
            } => {
                raw.kind = sys::TPP_LOG_ASSIST_BACKOFF_CHANGED;
                raw.data = sys::tpp_log_data_t {
                    assist_backoff: sys::tpp_log_assist_backoff_t {
                        backoff_ns,
                        consecutive_errors,
                        in_backoff,
                        reserved: [0; 3],
                    },
                };
            }
            LogPayload::AssistReprobe { elapsed_ns } => {
                raw.kind = sys::TPP_LOG_ASSIST_REPROBE;
                raw.data = sys::tpp_log_data_t {
                    assist_reprobe: sys::tpp_log_assist_reprobe_t { elapsed_ns },
                };
            }
            LogPayload::Unknown { kind } => {
                raw.kind = kind;
            }
        }
        raw
    }
}

impl fmt::Display for LogRecord {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        if let Some(cid) = self.contact_id {
            write!(f, "cid={cid} ")?;
        }
        f.write_str(self.payload.kind_name())?;
        match self.payload {
            LogPayload::ConfigRejected | LogPayload::EngineReset => Ok(()),
            LogPayload::EventBatchOverflow { dropped_event_type } => {
                write!(f, " dropped_event_type={dropped_event_type}")
            }
            LogPayload::TelemetryWindowChanged {
                observed_tail_ns,
                margin_ns,
                verify_window_ns,
                ceiling_ns,
                failed_open,
            } => write!(
                f,
                " tail_ns={observed_tail_ns} margin_ns={margin_ns} window_ns={verify_window_ns} ceiling_ns={ceiling_ns} failed_open={failed_open}"
            ),
            LogPayload::PalmLocked {
                reason,
                from_async_telemetry,
                x_mm,
                y_mm,
                major_mm,
                pressure,
                flags,
            } => write!(
                f,
                " reason={} async={from_async_telemetry} x={x_mm:.2} y={y_mm:.2} major={major_mm:.2} pressure={pressure:.3} flags={:#x}",
                reason.map_or("unknown", PalmLogReason::as_str),
                flags.bits()
            ),
            LogPayload::ThumbSuppressed {
                reason,
                x_mm,
                y_mm,
                major_mm,
                pressure,
                flags,
            } => write!(
                f,
                " reason={} x={x_mm:.2} y={y_mm:.2} major={major_mm:.2} pressure={pressure:.3} flags={:#x}",
                reason.map_or("unknown", PalmLogReason::as_str),
                flags.bits()
            ),
            LogPayload::PairSpanDropped {
                span_mm,
                max_span_mm,
                dropped_contact_id,
                kept_contact_id,
            } => write!(
                f,
                " span={span_mm:.2} max={max_span_mm:.2} dropped={dropped_contact_id} kept={kept_contact_id}"
            ),
            LogPayload::TelemetryCleared {
                age_ns,
                major_mm,
                minor_mm,
                pressure,
                x_mm,
                y_mm,
                flags,
                has_tap_anchor,
            } => write!(
                f,
                " major={major_mm:.2} minor={minor_mm:.2} pressure={pressure:.3} x={x_mm:.2} y={y_mm:.2} flags={:#x} age_ns={age_ns} anchor={has_tap_anchor}",
                flags.bits()
            ),
            LogPayload::ContactPromoted {
                reason,
                x_mm,
                y_mm,
                flags,
            } => write!(
                f,
                " reason={} x={x_mm:.2} y={y_mm:.2} flags={:#x}",
                reason.map_or("unknown", ContactPromoteReason::as_str),
                flags.bits()
            ),
            LogPayload::TapCancelled {
                reason,
                travel_mm,
                duration_s,
                fingers,
            } => write!(
                f,
                " reason={} fingers={fingers} travel={travel_mm:.2} duration={duration_s:.3}s",
                reason.map_or("unknown", TapCancelReason::as_str)
            ),
            LogPayload::TapVerifyWait {
                deadline_ns,
                button_code,
            } => write!(f, " btn={button_code:#x} deadline_ns={deadline_ns}"),
            LogPayload::TapCommitted {
                commit_path,
                button_code,
                fingers,
                verified,
                x_mm,
                y_mm,
                major_mm,
                pressure,
                travel_mm,
                duration_s,
                dt_since_key_s,
                flags,
            } => {
                write!(
                    f,
                    " path={} btn={button_code:#x} fingers={fingers} verified={verified} x={x_mm:.2} y={y_mm:.2} major={major_mm:.2} pressure={pressure:.3} travel={travel_mm:.2} duration={duration_s:.3}s",
                    commit_path.map_or("unknown", TapCommitPath::as_str)
                )?;
                if let Some(dt) = dt_since_key_s {
                    write!(f, " dt_since_key={dt:.3}s")?;
                } else {
                    f.write_str(" dt_since_key=none")?;
                }
                write!(f, " flags={:#x}", flags.bits())
            }
            LogPayload::DwtSuppressed { dt_since_key_s } => {
                write!(f, " dt_since_key={dt_since_key_s:.3}s")
            }
            LogPayload::ModeChanged { from, to, fingers } => {
                write!(
                    f,
                    " {}->{} fingers={fingers}",
                    from.map_or("UNKNOWN", LogMode::as_str),
                    to.map_or("UNKNOWN", LogMode::as_str)
                )
            }
            LogPayload::ScrollMomentumLaunch {
                vx_pt_s,
                vy_pt_s,
                speed_pt_s,
            } => write!(f, " vx={vx_pt_s:.1} vy={vy_pt_s:.1} speed={speed_pt_s:.1}"),
            LogPayload::ScrollMomentumCancel {
                reason,
                speed_pt_s,
                ..
            } => write!(
                f,
                " reason={} speed={speed_pt_s:.1}",
                reason.map_or("unknown", ScrollStopReason::as_str)
            ),
            LogPayload::PinchClassified {
                is_pinch,
                span_delta_mm,
                angle_deg,
                centroid_mm,
                rel_mm,
            } => write!(
                f,
                " is_pinch={is_pinch} span_delta={span_delta_mm:.2} angle={angle_deg:.2} centroid={centroid_mm:.2} rel={rel_mm:.2}"
            ),
            LogPayload::MultifingerDragState { from, to, fingers } => {
                write!(
                    f,
                    " {}->{} fingers={fingers}",
                    from.map_or("UNKNOWN", LogMultifingerDragState::as_str),
                    to.map_or("UNKNOWN", LogMultifingerDragState::as_str)
                )
            }
            LogPayload::AssistProbeFail {
                step,
                os_errno,
                part_id,
                rows,
                cols,
            } => write!(
                f,
                " step={} errno={os_errno} part={part_id:#x} grid={rows}x{cols}",
                step.map_or("unknown", AssistProbeStep::as_str)
            ),
            LogPayload::AssistReadOk {
                duration_ns,
                rows_read,
                n_targets,
                n_blobs,
                n_matched,
            } => write!(
                f,
                " dur_ns={duration_ns} rows={rows_read} targets={n_targets} blobs={n_blobs} matched={n_matched}"
            ),
            LogPayload::AssistReadErr {
                reason,
                os_errno,
                duration_ns,
                n_targets,
                consecutive_errors,
            } => write!(
                f,
                " reason={} errno={os_errno} dur_ns={duration_ns} targets={n_targets} errors={consecutive_errors}",
                reason.map_or("unknown", AssistErrorReason::as_str)
            ),
            LogPayload::AssistBackoffChanged {
                in_backoff,
                consecutive_errors,
                backoff_ns,
            } => write!(
                f,
                " in_backoff={in_backoff} errors={consecutive_errors} backoff_ns={backoff_ns}"
            ),
            LogPayload::AssistReprobe { elapsed_ns } => {
                write!(f, " elapsed_ns={elapsed_ns}")
            }
            LogPayload::Unknown { kind } => write!(f, " kind={kind}"),
        }
    }
}

/// Zero-allocation ordered batch of drained [`LogRecord`] entries plus overflow count.
#[must_use = "inspect or emit drained log records"]
#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct LogBatch {
    records: InlineBuf<LogRecord, { sys::TPP_LOG_RING_CAPACITY }>,
    /// Number of older log records overwritten due to ring overflow since the previous drain.
    pub dropped: u32,
}

impl LogBatch {
    /// Builds a [`LogBatch`] from a raw C slice of drained records and overflow count.
    ///
    /// Empty slots (`r.kind == 0`) are skipped. Any non-empty record that fails
    /// [`LogRecord::from_raw`] or overflows [`LOG_RING_CAPACITY`] increments [`Self::dropped`]
    /// (saturating at `u32::MAX`).
    ///
    /// # Safety
    /// Every element `r` in `raw` must satisfy the safety contract of [`LogRecord::from_raw`] (the
    /// active union arm of `r.data` matching `r.kind` must be validly initialized).
    pub unsafe fn from_raw_slice(raw: &[sys::tpp_log_record_t], mut dropped: u32) -> Self {
        let mut records = InlineBuf::new();
        for r in raw {
            if r.kind == 0 {
                continue;
            }
            // SAFETY: caller guarantees each element of `raw` has a validly initialized union arm.
            match unsafe { LogRecord::from_raw(*r) } {
                Some(parsed) => {
                    if !records.push(parsed) {
                        dropped = dropped.saturating_add(1);
                    }
                }
                None => {
                    dropped = dropped.saturating_add(1);
                }
            }
        }
        Self { records, dropped }
    }

    /// Drains raw C log records into a stack buffer using `fill` and decodes them into a
    /// [`LogBatch`].
    ///
    /// # Safety
    /// `fill(out_ptr, cap, dropped_out)` must not write past `cap` elements at `out_ptr`, must
    /// initialize `out_ptr[0..min(returned_count, cap)]` with valid C [`sys::tpp_log_record_t`]
    /// values (in particular any `bool` field in the active union arm for `kind` must hold `0` or
    /// `1`), and must leave `dropped_out` validly initialized.
    pub unsafe fn drain_with(
        fill: impl FnOnce(*mut sys::tpp_log_record_t, u32, *mut u32) -> u32,
    ) -> Self {
        let mut raw = [const { MaybeUninit::<sys::tpp_log_record_t>::uninit() };
            sys::TPP_LOG_RING_CAPACITY];
        let mut dropped = 0u32;
        let count = fill(
            raw.as_mut_ptr() as *mut sys::tpp_log_record_t,
            sys::TPP_LOG_RING_CAPACITY as u32,
            &mut dropped,
        ) as usize;
        let count = count.min(sys::TPP_LOG_RING_CAPACITY);
        let initialized = unsafe {
            core::slice::from_raw_parts(raw.as_ptr() as *const sys::tpp_log_record_t, count)
        };
        // SAFETY: `fill` initialized `initialized` with valid C `tpp_log_record_t` values.
        unsafe { Self::from_raw_slice(initialized, dropped) }
    }
}

impl_inline_batch!(
    LogBatch,
    LogBatchIntoIter,
    LogRecord,
    records,
    { sys::TPP_LOG_RING_CAPACITY },
    "log records"
);

#[cfg(test)]
mod tests {
    use core::ffi::CStr;

    use super::*;

    fn c_str(ptr: *const core::ffi::c_char) -> &'static str {
        assert!(!ptr.is_null());
        unsafe { CStr::from_ptr(ptr) }
            .to_str()
            .expect("valid UTF-8 C string")
    }

    fn make_raw(
        level: u32,
        subsystem: u32,
        kind: u32,
        contact_id: i32,
        data: sys::tpp_log_data_t,
    ) -> sys::tpp_log_record_t {
        sys::tpp_log_record_t {
            t_ns: 1_234_567,
            level,
            subsystem,
            kind,
            contact_id,
            data,
        }
    }

    #[test]
    fn c_ffi_name_lookups_match_rust_strings() {
        for level in [
            LogLevel::Off,
            LogLevel::Error,
            LogLevel::Warn,
            LogLevel::Info,
            LogLevel::Debug,
            LogLevel::Trace,
        ] {
            assert_eq!(c_str(unsafe { sys::tpp_log_level_name(level as u32) }), level.as_str());
            assert_eq!(level.to_string(), level.as_str());
        }
        assert_eq!(c_str(unsafe { sys::tpp_log_level_name(99) }), "UNKNOWN");

        for sub in [
            LogSubsystem::Engine,
            LogSubsystem::Contacts,
            LogSubsystem::Scroll,
            LogSubsystem::Tap,
            LogSubsystem::Gesture,
            LogSubsystem::Assist,
        ] {
            assert_eq!(
                c_str(unsafe { sys::tpp_log_subsystem_name(sub as u32) }),
                sub.as_str()
            );
            assert_eq!(sub.to_string(), sub.as_str());
            assert!(sub.bit().contains(sub.bit()));
        }
        assert_eq!(c_str(unsafe { sys::tpp_log_subsystem_name(0) }), "unknown");
        assert_eq!(
            c_str(unsafe { sys::tpp_log_subsystem_name(sys::TPP_LOG_SUBSYS_ALL) }),
            "unknown"
        );

        let kind_pairs: &[(u32, LogPayload)] = &[
            (sys::TPP_LOG_CONFIG_REJECTED, LogPayload::ConfigRejected),
            (
                sys::TPP_LOG_EVENT_BATCH_OVERFLOW,
                LogPayload::EventBatchOverflow {
                    dropped_event_type: 1,
                },
            ),
            (
                sys::TPP_LOG_TELEMETRY_WINDOW_CHANGED,
                LogPayload::TelemetryWindowChanged {
                    observed_tail_ns: 0,
                    margin_ns: 0,
                    verify_window_ns: 0,
                    ceiling_ns: 0,
                    failed_open: false,
                },
            ),
            (sys::TPP_LOG_ENGINE_RESET, LogPayload::EngineReset),
            (
                sys::TPP_LOG_PALM_LOCKED,
                LogPayload::PalmLocked {
                    reason: None,
                    from_async_telemetry: false,
                    x_mm: 0.0,
                    y_mm: 0.0,
                    major_mm: 0.0,
                    pressure: 0.0,
                    flags: ContactFlags::NONE,
                },
            ),
            (
                sys::TPP_LOG_THUMB_SUPPRESSED,
                LogPayload::ThumbSuppressed {
                    reason: None,
                    x_mm: 0.0,
                    y_mm: 0.0,
                    major_mm: 0.0,
                    pressure: 0.0,
                    flags: ContactFlags::NONE,
                },
            ),
            (
                sys::TPP_LOG_PAIR_SPAN_DROPPED,
                LogPayload::PairSpanDropped {
                    span_mm: 0.0,
                    max_span_mm: 0.0,
                    dropped_contact_id: 0,
                    kept_contact_id: 0,
                },
            ),
            (
                sys::TPP_LOG_TELEMETRY_CLEARED,
                LogPayload::TelemetryCleared {
                    age_ns: 0,
                    major_mm: 0.0,
                    minor_mm: 0.0,
                    pressure: 0.0,
                    x_mm: 0.0,
                    y_mm: 0.0,
                    flags: ContactFlags::NONE,
                    has_tap_anchor: false,
                },
            ),
            (
                sys::TPP_LOG_CONTACT_PROMOTED,
                LogPayload::ContactPromoted {
                    reason: None,
                    x_mm: 0.0,
                    y_mm: 0.0,
                    flags: ContactFlags::NONE,
                },
            ),
            (
                sys::TPP_LOG_TAP_CANCELLED,
                LogPayload::TapCancelled {
                    reason: None,
                    travel_mm: 0.0,
                    duration_s: 0.0,
                    fingers: 0,
                },
            ),
            (
                sys::TPP_LOG_TAP_VERIFY_WAIT,
                LogPayload::TapVerifyWait {
                    deadline_ns: 0,
                    button_code: 0,
                },
            ),
            (
                sys::TPP_LOG_TAP_COMMITTED,
                LogPayload::TapCommitted {
                    commit_path: None,
                    button_code: 0,
                    fingers: 0,
                    verified: false,
                    x_mm: 0.0,
                    y_mm: 0.0,
                    major_mm: 0.0,
                    pressure: 0.0,
                    travel_mm: 0.0,
                    duration_s: 0.0,
                    dt_since_key_s: None,
                    flags: ContactFlags::NONE,
                },
            ),
            (
                sys::TPP_LOG_DWT_SUPPRESSED,
                LogPayload::DwtSuppressed { dt_since_key_s: 0.0 },
            ),
            (
                sys::TPP_LOG_MODE_CHANGED,
                LogPayload::ModeChanged {
                    from: None,
                    to: None,
                    fingers: 0,
                },
            ),
            (
                sys::TPP_LOG_SCROLL_MOMENTUM_LAUNCH,
                LogPayload::ScrollMomentumLaunch {
                    vx_pt_s: 0.0,
                    vy_pt_s: 0.0,
                    speed_pt_s: 0.0,
                },
            ),
            (
                sys::TPP_LOG_SCROLL_MOMENTUM_CANCEL,
                LogPayload::ScrollMomentumCancel {
                    reason: None,
                    vx_pt_s: 0.0,
                    vy_pt_s: 0.0,
                    speed_pt_s: 0.0,
                },
            ),
            (
                sys::TPP_LOG_PINCH_CLASSIFIED,
                LogPayload::PinchClassified {
                    is_pinch: false,
                    span_delta_mm: 0.0,
                    angle_deg: 0.0,
                    centroid_mm: 0.0,
                    rel_mm: 0.0,
                },
            ),
            (
                sys::TPP_LOG_MULTIFINGER_DRAG_STATE,
                LogPayload::MultifingerDragState {
                    from: None,
                    to: None,
                    fingers: 0,
                },
            ),
            (
                sys::TPP_LOG_ASSIST_PROBE_FAIL,
                LogPayload::AssistProbeFail {
                    step: None,
                    os_errno: 0,
                    part_id: 0,
                    rows: 0,
                    cols: 0,
                },
            ),
            (
                sys::TPP_LOG_ASSIST_READ_OK,
                LogPayload::AssistReadOk {
                    duration_ns: 0,
                    rows_read: 0,
                    n_targets: 0,
                    n_blobs: 0,
                    n_matched: 0,
                },
            ),
            (
                sys::TPP_LOG_ASSIST_READ_ERR,
                LogPayload::AssistReadErr {
                    reason: None,
                    os_errno: 0,
                    duration_ns: 0,
                    n_targets: 0,
                    consecutive_errors: 0,
                },
            ),
            (
                sys::TPP_LOG_ASSIST_BACKOFF_CHANGED,
                LogPayload::AssistBackoffChanged {
                    in_backoff: false,
                    consecutive_errors: 0,
                    backoff_ns: 0,
                },
            ),
            (
                sys::TPP_LOG_ASSIST_REPROBE,
                LogPayload::AssistReprobe { elapsed_ns: 0 },
            ),
            (999, LogPayload::Unknown { kind: 999 }),
        ];

        for &(c_kind, payload) in kind_pairs {
            assert_eq!(c_str(unsafe { sys::tpp_log_kind_name(c_kind) }), payload.kind_name());
        }
        assert_eq!(c_str(unsafe { sys::tpp_log_kind_name(0) }), "unknown");
    }

    #[test]
    fn all_24_payload_variants_decode_and_display() {
        let zero = sys::tpp_log_data_t { raw: [0; 40] };
        let cases: &[(sys::tpp_log_record_t, &str)] = &[
            (
                make_raw(
                    sys::TPP_LOG_WARN,
                    sys::TPP_LOG_SUBSYS_ENGINE,
                    sys::TPP_LOG_CONFIG_REJECTED,
                    sys::TPP_LOG_CONTACT_ID_NONE,
                    zero,
                ),
                "config_rejected",
            ),
            (
                make_raw(
                    sys::TPP_LOG_WARN,
                    sys::TPP_LOG_SUBSYS_ENGINE,
                    sys::TPP_LOG_EVENT_BATCH_OVERFLOW,
                    sys::TPP_LOG_CONTACT_ID_NONE,
                    sys::tpp_log_data_t {
                        overflow: sys::tpp_log_engine_overflow_t {
                            dropped_event_type: 5,
                            reserved: 0,
                        },
                    },
                ),
                "event_batch_overflow dropped_event_type=5",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_ENGINE,
                    sys::TPP_LOG_TELEMETRY_WINDOW_CHANGED,
                    sys::TPP_LOG_CONTACT_ID_NONE,
                    sys::tpp_log_data_t {
                        telemetry_window: sys::tpp_log_telemetry_window_t {
                            observed_tail_ns: 50,
                            margin_ns: 12,
                            verify_window_ns: 62,
                            ceiling_ns: 80,
                            failed_open: false,
                            reserved: [0; 7],
                        },
                    },
                ),
                "telemetry_window_changed tail_ns=50 margin_ns=12 window_ns=62 ceiling_ns=80 failed_open=false",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_ENGINE,
                    sys::TPP_LOG_ENGINE_RESET,
                    sys::TPP_LOG_CONTACT_ID_NONE,
                    zero,
                ),
                "engine_reset",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_CONTACTS,
                    sys::TPP_LOG_PALM_LOCKED,
                    7,
                    sys::tpp_log_data_t {
                        palm: sys::tpp_log_palm_t {
                            x_mm: 12.5,
                            y_mm: 34.25,
                            major_mm: 24.5,
                            pressure: 0.125,
                            flags: sys::TPP_CONTACT_HAS_ELLIPSE | sys::TPP_CONTACT_HAS_PRESSURE,
                            reason: sys::TPP_LOG_PALM_REASON_ELLIPSE as u16,
                            from_async_telemetry: true,
                            reserved: 0,
                        },
                    },
                ),
                "cid=7 palm_locked reason=ellipse async=true x=12.50 y=34.25 major=24.50 pressure=0.125 flags=0xa",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_CONTACTS,
                    sys::TPP_LOG_THUMB_SUPPRESSED,
                    8,
                    sys::tpp_log_data_t {
                        palm: sys::tpp_log_palm_t {
                            x_mm: 60.0,
                            y_mm: 4.5,
                            major_mm: 14.0,
                            pressure: 0.42,
                            flags: sys::TPP_CONTACT_HAS_ELLIPSE | sys::TPP_CONTACT_HAS_PRESSURE,
                            reason: sys::TPP_LOG_PALM_REASON_THUMB_RESTING as u16,
                            from_async_telemetry: false,
                            reserved: 0,
                        },
                    },
                ),
                "cid=8 thumb_suppressed reason=thumb_resting x=60.00 y=4.50 major=14.00 pressure=0.420 flags=0xa",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_CONTACTS,
                    sys::TPP_LOG_PAIR_SPAN_DROPPED,
                    sys::TPP_LOG_CONTACT_ID_NONE,
                    sys::tpp_log_data_t {
                        pair_span: sys::tpp_log_pair_span_t {
                            span_mm: 92.5,
                            max_span_mm: 65.0,
                            dropped_contact_id: 2,
                            kept_contact_id: 1,
                        },
                    },
                ),
                "pair_span_dropped span=92.50 max=65.00 dropped=2 kept=1",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_CONTACTS,
                    sys::TPP_LOG_TELEMETRY_CLEARED,
                    9,
                    sys::tpp_log_data_t {
                        telemetry_cleared: sys::tpp_log_telemetry_cleared_t {
                            age_ns: 15_000,
                            major_mm: 7.5,
                            minor_mm: 5.25,
                            pressure: 0.8,
                            x_mm: 40.0,
                            y_mm: 30.0,
                            flags: sys::TPP_CONTACT_HAS_ELLIPSE,
                            has_tap_anchor: true,
                            reserved: [0; 7],
                        },
                    },
                ),
                "cid=9 telemetry_cleared major=7.50 minor=5.25 pressure=0.800 x=40.00 y=30.00 flags=0x2 age_ns=15000 anchor=true",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_CONTACTS,
                    sys::TPP_LOG_CONTACT_PROMOTED,
                    10,
                    sys::tpp_log_data_t {
                        contact_promoted: sys::tpp_log_contact_promoted_t {
                            x_mm: 16.0,
                            y_mm: 40.0,
                            reason: sys::TPP_LOG_PROMOTE_EDGE_PAIRED,
                            flags: sys::TPP_CONTACT_HAS_SIZE,
                        },
                    },
                ),
                "cid=10 contact_promoted reason=edge_paired x=16.00 y=40.00 flags=0x1",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_TAP,
                    sys::TPP_LOG_TAP_CANCELLED,
                    11,
                    sys::tpp_log_data_t {
                        tap_cancel: sys::tpp_log_tap_cancel_t {
                            travel_mm: 2.35,
                            duration_s: 0.045,
                            reason: sys::TPP_LOG_TAP_CANCEL_MOVE,
                            fingers: 1,
                        },
                    },
                ),
                "cid=11 tap_cancelled reason=move fingers=1 travel=2.35 duration=0.045s",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_TAP,
                    sys::TPP_LOG_TAP_VERIFY_WAIT,
                    12,
                    sys::tpp_log_data_t {
                        tap_verify: sys::tpp_log_tap_verify_t {
                            deadline_ns: 999,
                            button_code: sys::TPP_BTN_LEFT,
                            reserved: 0,
                        },
                    },
                ),
                "cid=12 tap_verify_wait btn=0x110 deadline_ns=999",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_TAP,
                    sys::TPP_LOG_TAP_COMMITTED,
                    13,
                    sys::tpp_log_data_t {
                        tap_commit: sys::tpp_log_tap_commit_t {
                            x_mm: 50.0,
                            y_mm: 30.0,
                            major_mm: 8.0,
                            pressure: 0.75,
                            travel_mm: 0.25,
                            duration_s: 0.03,
                            dt_since_key_s: 0.0,
                            flags: sys::TPP_CONTACT_HAS_ELLIPSE,
                            button_code: sys::TPP_BTN_LEFT,
                            commit_path: sys::TPP_LOG_TAP_COMMIT_IMMEDIATE as u8,
                            fingers: 1,
                            verified: true,
                            has_last_key: false,
                        },
                    },
                ),
                "cid=13 tap_committed path=immediate btn=0x110 fingers=1 verified=true x=50.00 y=30.00 major=8.00 pressure=0.750 travel=0.25 duration=0.030s dt_since_key=none flags=0x2",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_TAP,
                    sys::TPP_LOG_TAP_COMMITTED,
                    13,
                    sys::tpp_log_data_t {
                        tap_commit: sys::tpp_log_tap_commit_t {
                            x_mm: 50.0,
                            y_mm: 30.0,
                            major_mm: 8.0,
                            pressure: 0.75,
                            travel_mm: 0.25,
                            duration_s: 0.03,
                            dt_since_key_s: 0.425,
                            flags: sys::TPP_CONTACT_HAS_ELLIPSE,
                            button_code: sys::TPP_BTN_LEFT,
                            commit_path: sys::TPP_LOG_TAP_COMMIT_EARLY_RELEASE as u8,
                            fingers: 1,
                            verified: true,
                            has_last_key: true,
                        },
                    },
                ),
                "cid=13 tap_committed path=early_release btn=0x110 fingers=1 verified=true x=50.00 y=30.00 major=8.00 pressure=0.750 travel=0.25 duration=0.030s dt_since_key=0.425s flags=0x2",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_TAP,
                    sys::TPP_LOG_DWT_SUPPRESSED,
                    14,
                    sys::tpp_log_data_t {
                        dwt: sys::tpp_log_dwt_t {
                            dt_since_key_s: 0.125,
                        },
                    },
                ),
                "cid=14 dwt_suppressed dt_since_key=0.125s",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_SCROLL,
                    sys::TPP_LOG_MODE_CHANGED,
                    sys::TPP_LOG_CONTACT_ID_NONE,
                    sys::tpp_log_data_t {
                        state_change: sys::tpp_log_state_change_t {
                            from_state: sys::TPP_LOG_MODE_IDLE,
                            to_state: sys::TPP_LOG_MODE_TWO_FINGER,
                            fingers: 2,
                            reserved: 0,
                        },
                    },
                ),
                "mode_changed IDLE->TWO_FINGER fingers=2",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_SCROLL,
                    sys::TPP_LOG_SCROLL_MOMENTUM_LAUNCH,
                    sys::TPP_LOG_CONTACT_ID_NONE,
                    sys::tpp_log_data_t {
                        momentum: sys::tpp_log_momentum_t {
                            vx_pt_s: 12.5,
                            vy_pt_s: -340.0,
                            speed_pt_s: 340.2,
                            reason: 0,
                            reserved: 0,
                        },
                    },
                ),
                "scroll_momentum_launch vx=12.5 vy=-340.0 speed=340.2",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_SCROLL,
                    sys::TPP_LOG_SCROLL_MOMENTUM_CANCEL,
                    sys::TPP_LOG_CONTACT_ID_NONE,
                    sys::tpp_log_data_t {
                        momentum: sys::tpp_log_momentum_t {
                            vx_pt_s: 0.0,
                            vy_pt_s: -200.0,
                            speed_pt_s: 200.0,
                            reason: sys::TPP_SCROLL_STOP_TOUCH_CAUGHT,
                            reserved: 0,
                        },
                    },
                ),
                "scroll_momentum_cancel reason=touch_caught speed=200.0",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_GESTURE,
                    sys::TPP_LOG_PINCH_CLASSIFIED,
                    sys::TPP_LOG_CONTACT_ID_NONE,
                    sys::tpp_log_data_t {
                        pinch: sys::tpp_log_pinch_t {
                            span_delta_mm: 5.5,
                            angle_deg: 12.25,
                            centroid_mm: 1.0,
                            rel_mm: 6.0,
                            is_pinch: true,
                            reserved: [0; 7],
                        },
                    },
                ),
                "pinch_classified is_pinch=true span_delta=5.50 angle=12.25 centroid=1.00 rel=6.00",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_GESTURE,
                    sys::TPP_LOG_MULTIFINGER_DRAG_STATE,
                    sys::TPP_LOG_CONTACT_ID_NONE,
                    sys::tpp_log_data_t {
                        state_change: sys::tpp_log_state_change_t {
                            from_state: sys::TPP_LOG_MF_DRAG_ARMED,
                            to_state: sys::TPP_LOG_MF_DRAG_ACTIVE,
                            fingers: 3,
                            reserved: 0,
                        },
                    },
                ),
                "multifinger_drag_state ARMED->ACTIVE fingers=3",
            ),
            (
                make_raw(
                    sys::TPP_LOG_WARN,
                    sys::TPP_LOG_SUBSYS_ASSIST,
                    sys::TPP_LOG_ASSIST_PROBE_FAIL,
                    sys::TPP_LOG_CONTACT_ID_NONE,
                    sys::tpp_log_data_t {
                        assist_probe: sys::tpp_log_assist_probe_t {
                            step: sys::TPP_LOG_ASSIST_PROBE_SRAM_INIT,
                            os_errno: 5,
                            part_id: 0x3854,
                            rows: 19,
                            cols: 29,
                            reserved: 0,
                        },
                    },
                ),
                "assist_probe_fail step=sram_init errno=5 part=0x3854 grid=19x29",
            ),
            (
                make_raw(
                    sys::TPP_LOG_TRACE,
                    sys::TPP_LOG_SUBSYS_ASSIST,
                    sys::TPP_LOG_ASSIST_READ_OK,
                    sys::TPP_LOG_CONTACT_ID_NONE,
                    sys::tpp_log_data_t {
                        assist_read: sys::tpp_log_assist_read_t {
                            duration_ns: 12_000_000,
                            reason: 0,
                            os_errno: 0,
                            rows_read: 19,
                            n_blobs: 2,
                            n_matched: 1,
                            consecutive_errors: 0,
                            n_targets: 2,
                            reserved: 0,
                        },
                    },
                ),
                "assist_read_ok dur_ns=12000000 rows=19 targets=2 blobs=2 matched=1",
            ),
            (
                make_raw(
                    sys::TPP_LOG_WARN,
                    sys::TPP_LOG_SUBSYS_ASSIST,
                    sys::TPP_LOG_ASSIST_READ_ERR,
                    sys::TPP_LOG_CONTACT_ID_NONE,
                    sys::tpp_log_data_t {
                        assist_read: sys::tpp_log_assist_read_t {
                            duration_ns: 4_000_000,
                            reason: sys::TPP_LOG_ASSIST_ERR_IOCTL_FAIL,
                            os_errno: 11,
                            rows_read: 0,
                            n_blobs: 0,
                            n_matched: 0,
                            consecutive_errors: 2,
                            n_targets: 1,
                            reserved: 0,
                        },
                    },
                ),
                "assist_read_err reason=ioctl_fail errno=11 dur_ns=4000000 targets=1 errors=2",
            ),
            (
                make_raw(
                    sys::TPP_LOG_WARN,
                    sys::TPP_LOG_SUBSYS_ASSIST,
                    sys::TPP_LOG_ASSIST_BACKOFF_CHANGED,
                    sys::TPP_LOG_CONTACT_ID_NONE,
                    sys::tpp_log_data_t {
                        assist_backoff: sys::tpp_log_assist_backoff_t {
                            backoff_ns: 500_000_000,
                            consecutive_errors: 3,
                            in_backoff: true,
                            reserved: [0; 3],
                        },
                    },
                ),
                "assist_backoff_changed in_backoff=true errors=3 backoff_ns=500000000",
            ),
            (
                make_raw(
                    sys::TPP_LOG_INFO,
                    sys::TPP_LOG_SUBSYS_ASSIST,
                    sys::TPP_LOG_ASSIST_REPROBE,
                    sys::TPP_LOG_CONTACT_ID_NONE,
                    sys::tpp_log_data_t {
                        assist_reprobe: sys::tpp_log_assist_reprobe_t {
                            elapsed_ns: 5_000_000_000,
                        },
                    },
                ),
                "assist_reprobe elapsed_ns=5000000000",
            ),
            (
                make_raw(
                    sys::TPP_LOG_INFO,
                    sys::TPP_LOG_SUBSYS_ENGINE,
                    777,
                    sys::TPP_LOG_CONTACT_ID_NONE,
                    zero,
                ),
                "unknown kind=777",
            ),
        ];

        for &(raw, expected) in cases {
            let decoded = unsafe { LogRecord::from_raw(raw) }.expect("valid log record");
            assert_eq!(decoded.t_ns, 1_234_567);
            assert_eq!(decoded.to_string(), expected);
        }
    }

    #[test]
    fn unknown_payload_enums_decode_to_none_and_format_unknown() {
        let mode_raw = make_raw(
            sys::TPP_LOG_DEBUG,
            sys::TPP_LOG_SUBSYS_SCROLL,
            sys::TPP_LOG_MODE_CHANGED,
            sys::TPP_LOG_CONTACT_ID_NONE,
            sys::tpp_log_data_t {
                state_change: sys::tpp_log_state_change_t {
                    from_state: 99,
                    to_state: 100,
                    fingers: 1,
                    reserved: 0,
                },
            },
        );
        let mode = unsafe { LogRecord::from_raw(mode_raw) }.expect("mode record");
        assert_eq!(
            mode.payload,
            LogPayload::ModeChanged {
                from: None,
                to: None,
                fingers: 1,
            }
        );
        assert_eq!(mode.to_string(), "mode_changed UNKNOWN->UNKNOWN fingers=1");

        let drag_raw = make_raw(
            sys::TPP_LOG_DEBUG,
            sys::TPP_LOG_SUBSYS_GESTURE,
            sys::TPP_LOG_MULTIFINGER_DRAG_STATE,
            sys::TPP_LOG_CONTACT_ID_NONE,
            sys::tpp_log_data_t {
                state_change: sys::tpp_log_state_change_t {
                    from_state: 99,
                    to_state: 100,
                    fingers: 3,
                    reserved: 0,
                },
            },
        );
        let drag = unsafe { LogRecord::from_raw(drag_raw) }.expect("drag record");
        assert_eq!(
            drag.payload,
            LogPayload::MultifingerDragState {
                from: None,
                to: None,
                fingers: 3,
            }
        );
        assert_eq!(
            drag.to_string(),
            "multifinger_drag_state UNKNOWN->UNKNOWN fingers=3"
        );

        let mom_raw = make_raw(
            sys::TPP_LOG_DEBUG,
            sys::TPP_LOG_SUBSYS_SCROLL,
            sys::TPP_LOG_SCROLL_MOMENTUM_CANCEL,
            sys::TPP_LOG_CONTACT_ID_NONE,
            sys::tpp_log_data_t {
                momentum: sys::tpp_log_momentum_t {
                    vx_pt_s: 0.0,
                    vy_pt_s: 0.0,
                    speed_pt_s: 42.0,
                    reason: 99,
                    reserved: 0,
                },
            },
        );
        let mom = unsafe { LogRecord::from_raw(mom_raw) }.expect("momentum record");
        assert_eq!(
            mom.payload,
            LogPayload::ScrollMomentumCancel {
                reason: None,
                vx_pt_s: 0.0,
                vy_pt_s: 0.0,
                speed_pt_s: 42.0,
            }
        );
        assert_eq!(
            mom.to_string(),
            "scroll_momentum_cancel reason=unknown speed=42.0"
        );

        let extra_unknowns: &[(sys::tpp_log_record_t, &str)] = &[
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_CONTACTS,
                    sys::TPP_LOG_PALM_LOCKED,
                    1,
                    sys::tpp_log_data_t {
                        palm: sys::tpp_log_palm_t {
                            reason: 99,
                            ..Default::default()
                        },
                    },
                ),
                "reason=unknown",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_CONTACTS,
                    sys::TPP_LOG_THUMB_SUPPRESSED,
                    2,
                    sys::tpp_log_data_t {
                        palm: sys::tpp_log_palm_t {
                            reason: 99,
                            ..Default::default()
                        },
                    },
                ),
                "reason=unknown",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_CONTACTS,
                    sys::TPP_LOG_CONTACT_PROMOTED,
                    3,
                    sys::tpp_log_data_t {
                        contact_promoted: sys::tpp_log_contact_promoted_t {
                            reason: 99,
                            ..Default::default()
                        },
                    },
                ),
                "reason=unknown",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_TAP,
                    sys::TPP_LOG_TAP_CANCELLED,
                    4,
                    sys::tpp_log_data_t {
                        tap_cancel: sys::tpp_log_tap_cancel_t {
                            reason: 99,
                            ..Default::default()
                        },
                    },
                ),
                "reason=unknown",
            ),
            (
                make_raw(
                    sys::TPP_LOG_DEBUG,
                    sys::TPP_LOG_SUBSYS_TAP,
                    sys::TPP_LOG_TAP_COMMITTED,
                    5,
                    sys::tpp_log_data_t {
                        tap_commit: sys::tpp_log_tap_commit_t {
                            commit_path: 99,
                            ..Default::default()
                        },
                    },
                ),
                "path=unknown",
            ),
            (
                make_raw(
                    sys::TPP_LOG_WARN,
                    sys::TPP_LOG_SUBSYS_ASSIST,
                    sys::TPP_LOG_ASSIST_PROBE_FAIL,
                    sys::TPP_LOG_CONTACT_ID_NONE,
                    sys::tpp_log_data_t {
                        assist_probe: sys::tpp_log_assist_probe_t {
                            step: 99,
                            ..Default::default()
                        },
                    },
                ),
                "step=unknown",
            ),
            (
                make_raw(
                    sys::TPP_LOG_WARN,
                    sys::TPP_LOG_SUBSYS_ASSIST,
                    sys::TPP_LOG_ASSIST_READ_ERR,
                    sys::TPP_LOG_CONTACT_ID_NONE,
                    sys::tpp_log_data_t {
                        assist_read: sys::tpp_log_assist_read_t {
                            reason: 99,
                            ..Default::default()
                        },
                    },
                ),
                "reason=unknown",
            ),
        ];

        for &(raw, expected_substr) in extra_unknowns {
            let decoded = unsafe { LogRecord::from_raw(raw) }.expect("valid record");
            assert!(
                decoded.to_string().contains(expected_substr),
                "expected {:?} to contain {:?}",
                decoded.to_string(),
                expected_substr
            );
        }
    }

    #[test]
    fn from_raw_rejects_invalid_headers_and_batch_tracks_drops() {
        let zero = sys::tpp_log_data_t { raw: [0; 40] };
        let empty = make_raw(
            sys::TPP_LOG_WARN,
            sys::TPP_LOG_SUBSYS_ENGINE,
            0,
            sys::TPP_LOG_CONTACT_ID_NONE,
            zero,
        );
        let off = make_raw(
            sys::TPP_LOG_OFF,
            sys::TPP_LOG_SUBSYS_ENGINE,
            sys::TPP_LOG_ENGINE_RESET,
            sys::TPP_LOG_CONTACT_ID_NONE,
            zero,
        );
        let bad_level = make_raw(
            99,
            sys::TPP_LOG_SUBSYS_ENGINE,
            sys::TPP_LOG_ENGINE_RESET,
            sys::TPP_LOG_CONTACT_ID_NONE,
            zero,
        );
        let bad_subsys = make_raw(
            sys::TPP_LOG_WARN,
            sys::TPP_LOG_SUBSYS_ENGINE | sys::TPP_LOG_SUBSYS_TAP,
            sys::TPP_LOG_ENGINE_RESET,
            sys::TPP_LOG_CONTACT_ID_NONE,
            zero,
        );
        let valid = make_raw(
            sys::TPP_LOG_WARN,
            sys::TPP_LOG_SUBSYS_ENGINE,
            sys::TPP_LOG_ENGINE_RESET,
            sys::TPP_LOG_CONTACT_ID_NONE,
            zero,
        );

        assert!(unsafe { LogRecord::from_raw(empty) }.is_none());
        assert!(unsafe { LogRecord::from_raw(off) }.is_none());
        assert!(unsafe { LogRecord::from_raw(bad_level) }.is_none());
        assert!(unsafe { LogRecord::from_raw(bad_subsys) }.is_none());

        // Empty slot is skipped without incrementing dropped; 3 invalid non-empty records increment dropped.
        let mixed = [empty, off, bad_level, bad_subsys, valid];
        let batch = unsafe { LogBatch::from_raw_slice(&mixed, 2) };
        assert_eq!(batch.len(), 1);
        assert_eq!(batch.dropped, 5);
        assert_eq!(batch.as_ref().len(), 1);

        // Overflow past LOG_RING_CAPACITY increments dropped and saturates at u32::MAX.
        let oversized = [valid; LOG_RING_CAPACITY + 3];
        let ovf = unsafe { LogBatch::from_raw_slice(&oversized, u32::MAX - 1) };
        assert_eq!(ovf.len(), LOG_RING_CAPACITY);
        assert_eq!(ovf.dropped, u32::MAX);

        // LogBatch::drain_with and iterators (ref and by-value ExactSize + Fused).
        let drained = unsafe {
            LogBatch::drain_with(|out_ptr, cap, dropped_out| {
                assert_eq!(cap as usize, LOG_RING_CAPACITY);
                out_ptr.write(valid);
                out_ptr.add(1).write(valid);
                *dropped_out = 7;
                2
            })
        };
        assert_eq!(drained.len(), 2);
        assert_eq!(drained.dropped, 7);
        assert_eq!((&drained).into_iter().count(), 2);
        let mut iter = drained.into_iter();
        assert_eq!(iter.len(), 2);
        assert_eq!(iter.size_hint(), (2, Some(2)));
        assert!(iter.next().is_some());
        assert!(iter.next().is_some());
        assert!(iter.next().is_none());
        assert!(iter.next().is_none());
    }

    #[test]
    fn log_record_to_raw_roundtrip() {
        let samples = [
            LogRecord {
                t_ns: 123_456,
                level: LogLevel::Debug,
                subsystem: LogSubsystem::Tap,
                contact_id: Some(14),
                payload: LogPayload::TapCommitted {
                    commit_path: Some(TapCommitPath::EarlyRelease),
                    button_code: sys::TPP_BTN_LEFT,
                    fingers: 1,
                    verified: true,
                    x_mm: 55.5,
                    y_mm: 33.25,
                    major_mm: 9.5,
                    pressure: 0.75,
                    travel_mm: 0.12,
                    duration_s: 0.08,
                    dt_since_key_s: Some(1.5),
                    flags: ContactFlags::HAS_ELLIPSE | ContactFlags::HAS_PRESSURE,
                },
            },
            LogRecord {
                t_ns: 200_000,
                level: LogLevel::Warn,
                subsystem: LogSubsystem::Assist,
                contact_id: None,
                payload: LogPayload::AssistProbeFail {
                    step: Some(AssistProbeStep::Open),
                    os_errno: 13,
                    part_id: 0x0274,
                    rows: 19,
                    cols: 29,
                },
            },
            LogRecord {
                t_ns: 300_000,
                level: LogLevel::Info,
                subsystem: LogSubsystem::Scroll,
                contact_id: None,
                payload: LogPayload::ScrollMomentumCancel {
                    reason: Some(ScrollStopReason::Cancelled),
                    vx_pt_s: 12.0,
                    vy_pt_s: -24.0,
                    speed_pt_s: 26.8,
                },
            },
            LogRecord {
                t_ns: 400_000,
                level: LogLevel::Debug,
                subsystem: LogSubsystem::Contacts,
                contact_id: Some(3),
                payload: LogPayload::PalmLocked {
                    reason: Some(PalmLogReason::Ellipse),
                    from_async_telemetry: true,
                    x_mm: 12.0,
                    y_mm: 24.0,
                    major_mm: 26.5,
                    pressure: 0.42,
                    flags: ContactFlags::HAS_ELLIPSE,
                },
            },
        ];

        for rec in samples {
            let raw = rec.to_raw();
            let decoded = unsafe { LogRecord::from_raw(raw) }.expect("valid round-trip record");
            assert_eq!(decoded, rec);
        }
    }

    #[test]
    fn log_filter_parse_effective_and_allows() {
        let def = LogFilter::parse(None);
        assert_eq!(def, LogFilter::uniform(LogLevel::Warn));
        assert_eq!(def.c_filter(), (LogLevel::Warn, LogSubsystems::ALL));
        assert!(def.is_enabled());
        assert_eq!(LogFilter::parse(Some("   ")), def);
        assert_eq!(LogFilter::parse(Some("debug\0tap=off")), def);
        assert_eq!(LogFilter::parse(Some("nonsense=bogus")), def);

        let off = LogFilter::parse(Some("off"));
        assert!(!off.is_enabled());
        assert_eq!(off.c_filter(), (LogLevel::Off, LogSubsystems::NONE));
        assert_eq!(
            off.effective_c_filter(true),
            (LogLevel::Debug, LogSubsystems::ALL)
        );

        let spec = LogFilter::parse(Some("contacts=debug, tap=debug, assist=trace"));
        assert_eq!(spec.level_for(LogSubsystem::Contacts), LogLevel::Debug);
        assert_eq!(spec.level_for(LogSubsystem::Tap), LogLevel::Debug);
        assert_eq!(spec.level_for(LogSubsystem::Assist), LogLevel::Trace);
        assert_eq!(spec.level_for(LogSubsystem::Engine), LogLevel::Off);
        assert_eq!(
            spec.c_filter(),
            (
                LogLevel::Trace,
                LogSubsystems::CONTACTS | LogSubsystems::TAP | LogSubsystems::ASSIST,
            )
        );

        let mixed = LogFilter::parse(Some("warn,tap=debug,assist=off"));
        assert_eq!(mixed.level_for(LogSubsystem::Engine), LogLevel::Warn);
        assert_eq!(mixed.level_for(LogSubsystem::Tap), LogLevel::Debug);
        assert_eq!(mixed.level_for(LogSubsystem::Assist), LogLevel::Off);
        assert_eq!(
            mixed.c_filter(),
            (LogLevel::Debug, LogSubsystems::ALL & !LogSubsystems::ASSIST)
        );

        let tap_dbg = LogRecord {
            t_ns: 1,
            level: LogLevel::Debug,
            subsystem: LogSubsystem::Tap,
            contact_id: None,
            payload: LogPayload::ConfigRejected,
        };
        let eng_dbg = LogRecord {
            subsystem: LogSubsystem::Engine,
            ..tap_dbg
        };
        let eng_warn = LogRecord {
            level: LogLevel::Warn,
            ..eng_dbg
        };
        assert!(mixed.allows(&tap_dbg));
        assert!(!mixed.allows(&eng_dbg));
        assert!(mixed.allows(&eng_warn));
    }
}
