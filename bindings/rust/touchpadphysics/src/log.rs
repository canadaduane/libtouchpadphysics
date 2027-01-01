use core::fmt;
use core::mem::MaybeUninit;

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
        from: LogMode,
        to: LogMode,
        fingers: i32,
    },
    ScrollMomentumLaunch {
        vx_pt_s: f64,
        vy_pt_s: f64,
        speed_pt_s: f64,
    },
    ScrollMomentumCancel {
        reason: ScrollStopReason,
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
        from: LogMultifingerDragState,
        to: LogMultifingerDragState,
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
    /// Decodes a raw C [`sys::tpp_log_record_t`]. Returns `None` when `kind == 0` or level/subsystem
    /// metadata is unrecognized.
    ///
    /// # Safety
    /// The active union arm of `raw.data` matching `raw.kind` must be validly initialized (in
    /// particular any `bool` field in that arm must hold `0` or `1`, as produced by the C library).
    pub unsafe fn from_raw(raw: sys::tpp_log_record_t) -> Option<Self> {
        if raw.kind == 0 {
            return None;
        }
        let level = LogLevel::from_raw(raw.level)?;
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
                        from: LogMode::from_raw(sc.from_state).unwrap_or(LogMode::Idle),
                        to: LogMode::from_raw(sc.to_state).unwrap_or(LogMode::Idle),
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
                        reason: ScrollStopReason::from_raw(m.reason),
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
                        from: LogMultifingerDragState::from_raw(sc.from_state)
                            .unwrap_or(LogMultifingerDragState::Idle),
                        to: LogMultifingerDragState::from_raw(sc.to_state)
                            .unwrap_or(LogMultifingerDragState::Idle),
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
                flags,
            } => write!(
                f,
                " reason={} x={x_mm:.2} y={y_mm:.2} flags={:#x}",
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
                write!(f, " {from}->{to} fingers={fingers}")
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
            } => write!(f, " reason={reason:?} speed={speed_pt_s:.1}"),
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
                write!(f, " {from}->{to} fingers={fingers}")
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
    /// # Safety
    /// Every element `r` in `raw` must satisfy the safety contract of [`LogRecord::from_raw`] (the
    /// active union arm of `r.data` matching `r.kind` must be validly initialized).
    pub unsafe fn from_raw_slice(raw: &[sys::tpp_log_record_t], dropped: u32) -> Self {
        let mut records = InlineBuf::new();
        for r in raw {
            // SAFETY: caller guarantees each element of `raw` has a validly initialized union arm.
            if let Some(parsed) = unsafe { LogRecord::from_raw(*r) } {
                records.push(parsed);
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
