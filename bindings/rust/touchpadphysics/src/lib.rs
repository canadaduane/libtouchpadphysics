//! Safe Rust bindings to `libtouchpadphysics` with zero external system dependencies.
//!
//! Provides [`Engine`] for VSync-paced touchpad physics, [`EvdevDecoder`] for pure Type B
//! multitouch decoding, and Linux `evdev` ioctl helpers for capability probing and slot sync.

mod evdev;
#[macro_use]
mod inline_buf;

use core::fmt;
use core::mem::MaybeUninit;
use core::ptr::NonNull;

use touchpadphysics_sys as sys;

pub use evdev::*;
use inline_buf::InlineBuf;

pub const MAX_CONTACTS: usize = sys::TPP_MAX_CONTACTS;
pub const BTN_LEFT: u32 = sys::TPP_BTN_LEFT;
pub const BTN_RIGHT: u32 = sys::TPP_BTN_RIGHT;
pub const BTN_MIDDLE: u32 = sys::TPP_BTN_MIDDLE;
pub const DEFAULT_LOOKBACK_NS: u64 = sys::TPP_DEFAULT_LOOKBACK_NS;
pub const MAX_LOOKBACK_NS: u64 = sys::TPP_MAX_LOOKBACK_NS;
pub const MAX_FIRMWARE_DEADBAND_MM: f64 = sys::TPP_MAX_FIRMWARE_DEADBAND_MM;
pub const MAX_TOUCHDOWN_MM: f64 = sys::TPP_MAX_TOUCHDOWN_MM;
pub const MAX_REVERSAL_CUSHION_MM: f64 = sys::TPP_MAX_REVERSAL_CUSHION_MM;
pub const DEFAULT_FRICTION_SMOOTH_TAU_S: f64 = sys::TPP_DEFAULT_FRICTION_SMOOTH_TAU_S;
pub const MAX_FRICTION_SMOOTH_TAU_S: f64 = sys::TPP_MAX_FRICTION_SMOOTH_TAU_S;
pub const DEFAULT_FINE_SCALE: f64 = sys::TPP_DEFAULT_FINE_SCALE;
pub const MIN_FINE_SCALE: f64 = sys::TPP_MIN_FINE_SCALE;
pub const MAX_FINE_SCALE: f64 = sys::TPP_MAX_FINE_SCALE;
pub const GESTURE_PX_PER_MM: f64 = sys::TPP_GESTURE_PX_PER_MM;

macro_rules! bitflags_u32 {
    (
        $(#[$meta:meta])*
        $vis:vis struct $name:ident {
            const ALL = $all:expr;
            $(
                $cvis:vis const $cname:ident = $cval:expr;
            )*
        }
    ) => {
        $(#[$meta])*
        #[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
        $vis struct $name(u32);

        impl $name {
            pub const NONE: Self = Self(0);
            pub const ALL: Self = Self($all);
            $(
                $cvis const $cname: Self = Self($cval);
            )*

            /// Constructs flags from a raw bitmask, clearing any unrecognized bits outside
            /// [`Self::ALL`].
            pub const fn from_bits(bits: u32) -> Self {
                Self(bits & Self::ALL.0)
            }

            pub const fn bits(self) -> u32 {
                self.0
            }

            pub const fn is_empty(self) -> bool {
                self.0 == 0
            }

            pub const fn contains(self, other: Self) -> bool {
                (self.0 & other.0) == other.0
            }
        }

        impl core::ops::BitOr for $name {
            type Output = Self;

            fn bitor(self, rhs: Self) -> Self::Output {
                Self(self.0 | rhs.0)
            }
        }

        impl core::ops::BitOrAssign for $name {
            fn bitor_assign(&mut self, rhs: Self) {
                self.0 |= rhs.0;
            }
        }

        impl core::ops::BitAnd for $name {
            type Output = Self;

            fn bitand(self, rhs: Self) -> Self::Output {
                Self(self.0 & rhs.0)
            }
        }

        impl core::ops::BitAndAssign for $name {
            fn bitand_assign(&mut self, rhs: Self) {
                self.0 &= rhs.0;
            }
        }

        impl core::ops::Not for $name {
            type Output = Self;

            fn not(self) -> Self::Output {
                Self(!self.0 & Self::ALL.0)
            }
        }
    };
}

mod log;
pub use log::*;

/// Physical touchpad geometry and timing configuration passed to [`Engine::new`] and
/// [`EvdevDecoder::new`].
///
/// Both `width_mm` and `height_mm` must be finite and greater than zero. Setting `lookback_ns`
/// to `0` applies [`DEFAULT_LOOKBACK_NS`]; non-zero values must not exceed [`MAX_LOOKBACK_NS`].
/// `x_counts` and `y_counts` hold the logical axis spans (`max - min`) for coarse-sensor
/// quantization smoothing; `0` disables smoothing on that axis.
/// `firmware_deadband_mm` reports sensor MCU hysteresis in millimeters (`0.0` by default; valid
/// range `[0.0, MAX_FIRMWARE_DEADBAND_MM]`).
#[derive(Debug, Copy, Clone, PartialEq)]
pub struct DeviceInfo {
    pub width_mm: f64,
    pub height_mm: f64,
    pub lookback_ns: u64,
    pub is_clickpad: bool,
    pub x_counts: u32,
    pub y_counts: u32,
    pub firmware_deadband_mm: f64,
}

impl DeviceInfo {
    /// Returns `true` if `width_mm` and `height_mm` are finite and greater than zero,
    /// `lookback_ns` is in `[0, MAX_LOOKBACK_NS]`, and `firmware_deadband_mm` is finite and in
    /// `[0.0, MAX_FIRMWARE_DEADBAND_MM]`.
    pub fn is_valid(&self) -> bool {
        let raw: sys::tpp_device_info_t = (*self).into();
        unsafe { sys::tpp_device_info_validate(&raw) }
    }
}

impl From<DeviceInfo> for sys::tpp_device_info_t {
    fn from(d: DeviceInfo) -> Self {
        Self {
            width_mm: d.width_mm,
            height_mm: d.height_mm,
            lookback_ns: d.lookback_ns,
            is_clickpad: d.is_clickpad,
            reserved: [0; 7],
            x_counts: d.x_counts,
            y_counts: d.y_counts,
            firmware_deadband_mm: d.firmware_deadband_mm,
        }
    }
}

impl From<sys::tpp_device_info_t> for DeviceInfo {
    fn from(d: sys::tpp_device_info_t) -> Self {
        Self {
            width_mm: d.width_mm,
            height_mm: d.height_mm,
            lookback_ns: d.lookback_ns,
            is_clickpad: d.is_clickpad,
            x_counts: d.x_counts,
            y_counts: d.y_counts,
            firmware_deadband_mm: d.firmware_deadband_mm,
        }
    }
}

/// Drag-lock mode controlling whether `BTN_LEFT` stays held after lifting mid-drag.
#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq, Default)]
pub enum DragLock {
    #[default]
    None = sys::TPP_DRAG_LOCK_NONE,
    Timeout = sys::TPP_DRAG_LOCK_TIMEOUT,
    Sticky = sys::TPP_DRAG_LOCK_STICKY,
}

impl DragLock {
    fn from_raw(v: u32) -> Self {
        match v {
            sys::TPP_DRAG_LOCK_TIMEOUT => Self::Timeout,
            sys::TPP_DRAG_LOCK_STICKY => Self::Sticky,
            _ => Self::None,
        }
    }
}

/// Multi-finger tap button assignment (`1/2/3`-finger mapping).
#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq, Default)]
pub enum TapButtonMap {
    #[default]
    LeftRightMiddle = sys::TPP_TAP_MAP_LRM,
    LeftMiddleRight = sys::TPP_TAP_MAP_LMR,
}

impl TapButtonMap {
    fn from_raw(v: u32) -> Self {
        match v {
            sys::TPP_TAP_MAP_LMR => Self::LeftMiddleRight,
            _ => Self::LeftRightMiddle,
        }
    }
}

/// Physical click method on single-switch clickpads (`DeviceInfo::is_clickpad == true`).
#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq, Default)]
pub enum ClickMethod {
    #[default]
    Clickfinger = sys::TPP_CLICK_METHOD_CLICKFINGER,
    ButtonAreas = sys::TPP_CLICK_METHOD_BUTTON_AREAS,
    None = sys::TPP_CLICK_METHOD_NONE,
}

impl ClickMethod {
    fn from_raw(v: u32) -> Self {
        match v {
            sys::TPP_CLICK_METHOD_BUTTON_AREAS => Self::ButtonAreas,
            sys::TPP_CLICK_METHOD_NONE => Self::None,
            _ => Self::Clickfinger,
        }
    }
}

/// Pointer acceleration profile.
#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq, Default)]
pub enum AccelProfile {
    #[default]
    Adaptive = sys::TPP_ACCEL_ADAPTIVE,
    Flat = sys::TPP_ACCEL_FLAT,
}

impl AccelProfile {
    fn from_raw(v: u32) -> Self {
        match v {
            sys::TPP_ACCEL_FLAT => Self::Flat,
            _ => Self::Adaptive,
        }
    }
}

/// Touchpad scrolling gesture method.
#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq, Default)]
pub enum ScrollMethod {
    #[default]
    TwoFinger = sys::TPP_SCROLL_TWO_FINGER,
    Edge = sys::TPP_SCROLL_EDGE,
    None = sys::TPP_SCROLL_NONE,
}

impl ScrollMethod {
    fn from_raw(v: u32) -> Self {
        match v {
            sys::TPP_SCROLL_EDGE => Self::Edge,
            sys::TPP_SCROLL_NONE => Self::None,
            _ => Self::TwoFinger,
        }
    }
}

/// Multi-finger dragging mode (3-finger or 4-finger drag holding `BTN_LEFT`).
#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq, Default)]
pub enum MultifingerDrag {
    #[default]
    None = sys::TPP_MULTIFINGER_DRAG_NONE,
    ThreeFingers = sys::TPP_MULTIFINGER_DRAG_3_FINGERS,
    FourFingers = sys::TPP_MULTIFINGER_DRAG_4_FINGERS,
}

impl MultifingerDrag {
    fn from_raw(v: u32) -> Self {
        match v {
            sys::TPP_MULTIFINGER_DRAG_3_FINGERS => Self::ThreeFingers,
            sys::TPP_MULTIFINGER_DRAG_4_FINGERS => Self::FourFingers,
            _ => Self::None,
        }
    }
}

/// Runtime touchpad behavior configuration.
#[derive(Debug, Copy, Clone, PartialEq)]
pub struct Config {
    pub pointer_scale: f64,
    pub scroll_scale: f64,
    pub fine_pointer_scale: f64,
    pub fine_scroll_scale: f64,
    pub dwt_timeout_s: f64,
    pub tap_drag_timeout_s: f64,
    pub tap_drag_lock_timeout_s: f64,
    pub multifinger_drag_timeout_s: f64,
    pub pointer_touchdown_mm: f64,
    pub scroll_touchdown_mm: f64,
    pub reversal_cushion_mm: f64,
    pub scroll_friction_smooth_tau_s: f64,
    pub tap_drag_lock: DragLock,
    pub tap_button_map: TapButtonMap,
    pub click_method: ClickMethod,
    pub accel_profile: AccelProfile,
    pub scroll_method: ScrollMethod,
    pub multifinger_drag: MultifingerDrag,
    pub natural_scroll: bool,
    pub tap_to_click: bool,
    pub tap_drag: bool,
    pub momentum_enabled: bool,
    pub disable_while_typing: bool,
    pub left_handed: bool,
    pub middle_button_emulation: bool,
    pub pinch_enabled: bool,
}

/// Counts of valid and rejected entries returned by [`Config::apply_overrides`].
#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct ConfigOverrideResult {
    pub applied: u32,
    pub rejected: u32,
}

impl Config {
    /// Returns `true` if `pointer_scale` and `scroll_scale` are finite and greater than zero,
    /// `fine_pointer_scale` and `fine_scroll_scale` lie in `[MIN_FINE_SCALE, MAX_FINE_SCALE]`,
    /// timeouts are finite and non-negative, `pointer_touchdown_mm` and `scroll_touchdown_mm`
    /// lie in `[0.0, MAX_TOUCHDOWN_MM]`, `reversal_cushion_mm` lies in
    /// `[0.0, MAX_REVERSAL_CUSHION_MM]`, and `scroll_friction_smooth_tau_s` lies in
    /// `[0.0, MAX_FRICTION_SMOOTH_TAU_S]`.
    pub fn is_valid(&self) -> bool {
        let raw: sys::tpp_config_t = (*self).into();
        unsafe { sys::tpp_config_validate(&raw) }
    }

    /// Applies comma-separated `key=value` overrides (exact C `tpp_config_t` field names,
    /// ASCII case-insensitive) onto `self`, validating each entry before committing.
    ///
    /// Invalid or out-of-range entries leave `self` unchanged and increment `rejected`.
    /// Returns `ConfigOverrideResult { applied: 0, rejected: 1 }` if `spec` contains an
    /// interior NUL byte.
    pub fn apply_overrides(&mut self, spec: &str) -> ConfigOverrideResult {
        let Ok(c_spec) = std::ffi::CString::new(spec) else {
            return ConfigOverrideResult {
                applied: 0,
                rejected: 1,
            };
        };
        let mut raw: sys::tpp_config_t = (*self).into();
        let res = unsafe { sys::tpp_config_apply_overrides(&mut raw, c_spec.as_ptr()) };
        if res.applied > 0 {
            *self = raw.into();
        }
        ConfigOverrideResult {
            applied: res.applied,
            rejected: res.rejected,
        }
    }
}

impl Default for Config {
    fn default() -> Self {
        let mut raw = MaybeUninit::<sys::tpp_config_t>::uninit();
        unsafe {
            sys::tpp_config_default(raw.as_mut_ptr());
            raw.assume_init().into()
        }
    }
}

impl From<Config> for sys::tpp_config_t {
    fn from(c: Config) -> Self {
        Self {
            pointer_scale: c.pointer_scale,
            scroll_scale: c.scroll_scale,
            fine_pointer_scale: c.fine_pointer_scale,
            fine_scroll_scale: c.fine_scroll_scale,
            dwt_timeout_s: c.dwt_timeout_s,
            tap_drag_timeout_s: c.tap_drag_timeout_s,
            tap_drag_lock_timeout_s: c.tap_drag_lock_timeout_s,
            multifinger_drag_timeout_s: c.multifinger_drag_timeout_s,
            pointer_touchdown_mm: c.pointer_touchdown_mm,
            scroll_touchdown_mm: c.scroll_touchdown_mm,
            reversal_cushion_mm: c.reversal_cushion_mm,
            scroll_friction_smooth_tau_s: c.scroll_friction_smooth_tau_s,
            tap_drag_lock: c.tap_drag_lock as u32,
            tap_button_map: c.tap_button_map as u32,
            click_method: c.click_method as u32,
            accel_profile: c.accel_profile as u32,
            scroll_method: c.scroll_method as u32,
            multifinger_drag: c.multifinger_drag as u32,
            natural_scroll: c.natural_scroll,
            tap_to_click: c.tap_to_click,
            tap_drag: c.tap_drag,
            momentum_enabled: c.momentum_enabled,
            disable_while_typing: c.disable_while_typing,
            left_handed: c.left_handed,
            middle_button_emulation: c.middle_button_emulation,
            pinch_enabled: c.pinch_enabled,
        }
    }
}

impl From<sys::tpp_config_t> for Config {
    fn from(c: sys::tpp_config_t) -> Self {
        Self {
            pointer_scale: c.pointer_scale,
            scroll_scale: c.scroll_scale,
            fine_pointer_scale: c.fine_pointer_scale,
            fine_scroll_scale: c.fine_scroll_scale,
            dwt_timeout_s: c.dwt_timeout_s,
            tap_drag_timeout_s: c.tap_drag_timeout_s,
            tap_drag_lock_timeout_s: c.tap_drag_lock_timeout_s,
            multifinger_drag_timeout_s: c.multifinger_drag_timeout_s,
            pointer_touchdown_mm: c.pointer_touchdown_mm,
            scroll_touchdown_mm: c.scroll_touchdown_mm,
            reversal_cushion_mm: c.reversal_cushion_mm,
            scroll_friction_smooth_tau_s: c.scroll_friction_smooth_tau_s,
            tap_drag_lock: DragLock::from_raw(c.tap_drag_lock),
            tap_button_map: TapButtonMap::from_raw(c.tap_button_map),
            click_method: ClickMethod::from_raw(c.click_method),
            accel_profile: AccelProfile::from_raw(c.accel_profile),
            scroll_method: ScrollMethod::from_raw(c.scroll_method),
            multifinger_drag: MultifingerDrag::from_raw(c.multifinger_drag),
            natural_scroll: c.natural_scroll,
            tap_to_click: c.tap_to_click,
            tap_drag: c.tap_drag,
            momentum_enabled: c.momentum_enabled,
            disable_while_typing: c.disable_while_typing,
            left_handed: c.left_handed,
            middle_button_emulation: c.middle_button_emulation,
            pinch_enabled: c.pinch_enabled,
        }
    }
}

/// Lifecycle state of a single multitouch contact.
#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq, Default)]
pub enum ContactState {
    #[default]
    NotTouching = sys::TPP_CONTACT_NOT_TOUCHING,
    StartInRange = sys::TPP_CONTACT_START_IN_RANGE,
    Hover = sys::TPP_CONTACT_HOVER,
    MakeTouch = sys::TPP_CONTACT_MAKE_TOUCH,
    Touching = sys::TPP_CONTACT_TOUCHING,
    BreakTouch = sys::TPP_CONTACT_BREAK_TOUCH,
}

impl ContactState {
    fn from_raw(v: u32) -> Self {
        match v {
            sys::TPP_CONTACT_START_IN_RANGE => Self::StartInRange,
            sys::TPP_CONTACT_HOVER => Self::Hover,
            sys::TPP_CONTACT_MAKE_TOUCH => Self::MakeTouch,
            sys::TPP_CONTACT_TOUCHING => Self::Touching,
            sys::TPP_CONTACT_BREAK_TOUCH => Self::BreakTouch,
            _ => Self::NotTouching,
        }
    }
}

bitflags_u32! {
    /// Bitmask of populated physical geometry and firmware classification fields on [`Contact`]
    /// and [`ContactTelemetry`].
    pub struct ContactFlags {
        const ALL = sys::TPP_CONTACT_HAS_SIZE | sys::TPP_CONTACT_TELEMETRY_FLAGS_MASK;
        pub const HAS_SIZE = sys::TPP_CONTACT_HAS_SIZE;
        pub const HAS_ELLIPSE = sys::TPP_CONTACT_HAS_ELLIPSE;
        pub const HAS_ORIENTATION = sys::TPP_CONTACT_HAS_ORIENTATION;
        pub const HAS_PRESSURE = sys::TPP_CONTACT_HAS_PRESSURE;
        pub const FW_PALM = sys::TPP_CONTACT_FW_PALM;
        pub const TELEMETRY_MASK = sys::TPP_CONTACT_TELEMETRY_FLAGS_MASK;
    }
}

fn set_ellipse_fields(
    flags: &mut u32,
    major: &mut f64,
    minor: &mut f64,
    major_mm: f64,
    minor_mm: f64,
) {
    if major_mm.is_finite() && major_mm > 0.0 && minor_mm.is_finite() && minor_mm > 0.0 {
        *major = major_mm;
        *minor = minor_mm;
        *flags |= sys::TPP_CONTACT_HAS_ELLIPSE;
    } else {
        *major = 0.0;
        *minor = 0.0;
        *flags &= !sys::TPP_CONTACT_HAS_ELLIPSE;
    }
}

fn set_orientation_field(flags: &mut u32, orientation: &mut f64, orientation_rad: f64) {
    if orientation_rad.is_finite() {
        *orientation = orientation_rad;
        *flags |= sys::TPP_CONTACT_HAS_ORIENTATION;
    } else {
        *orientation = 0.0;
        *flags &= !sys::TPP_CONTACT_HAS_ORIENTATION;
    }
}

fn set_pressure_field(flags: &mut u32, pressure: &mut f64, value: f64) {
    if value.is_finite() && value >= 0.0 {
        *pressure = value;
        *flags |= sys::TPP_CONTACT_HAS_PRESSURE;
    } else {
        *pressure = 0.0;
        *flags &= !sys::TPP_CONTACT_HAS_PRESSURE;
    }
}

fn set_fw_palm_flag(flags: &mut u32, is_palm: bool) {
    if is_palm {
        *flags |= sys::TPP_CONTACT_FW_PALM;
    } else {
        *flags &= !sys::TPP_CONTACT_FW_PALM;
    }
}

/// Single multitouch contact in touchpad coordinates (`x_mm` from the left edge, `y_mm` from the
/// bottom edge).
#[derive(Debug, Copy, Clone, PartialEq)]
#[repr(transparent)]
pub struct Contact(sys::tpp_contact_t);

impl Contact {
    pub(crate) const fn from_raw(raw: sys::tpp_contact_t) -> Self {
        Self(raw)
    }

    /// Returns the underlying raw C [`sys::tpp_contact_t`].
    pub const fn to_raw(self) -> sys::tpp_contact_t {
        self.0
    }

    /// Creates a contact with no optional geometry or pressure metadata populated.
    pub fn new(id: i32, state: ContactState, x_mm: f64, y_mm: f64) -> Self {
        Self(sys::tpp_contact_t {
            id,
            state: state as u32,
            flags: 0,
            reserved: 0,
            x_mm,
            y_mm,
            size: 0.0,
            major_mm: 0.0,
            minor_mm: 0.0,
            orientation_rad: 0.0,
            pressure: 0.0,
        })
    }

    /// Sets normalized contact area when `size` is finite and greater than zero; otherwise clears
    /// [`ContactFlags::HAS_SIZE`] and zeros the field.
    pub fn with_size(mut self, size: f64) -> Self {
        if size.is_finite() && size > 0.0 {
            self.0.size = size;
            self.0.flags |= sys::TPP_CONTACT_HAS_SIZE;
        } else {
            self.0.size = 0.0;
            self.0.flags &= !sys::TPP_CONTACT_HAS_SIZE;
        }
        self
    }

    /// Sets physical contact ellipse axes in millimeters when both are finite and greater than
    /// zero; otherwise clears [`ContactFlags::HAS_ELLIPSE`] and zeros both fields.
    pub fn with_ellipse(mut self, major_mm: f64, minor_mm: f64) -> Self {
        set_ellipse_fields(
            &mut self.0.flags,
            &mut self.0.major_mm,
            &mut self.0.minor_mm,
            major_mm,
            minor_mm,
        );
        self
    }

    /// Sets ellipse major-axis angle in radians when finite; otherwise clears
    /// [`ContactFlags::HAS_ORIENTATION`] and zeros the field.
    pub fn with_orientation(mut self, orientation_rad: f64) -> Self {
        set_orientation_field(
            &mut self.0.flags,
            &mut self.0.orientation_rad,
            orientation_rad,
        );
        self
    }

    /// Sets calibrated contact pressure when finite and non-negative; otherwise clears
    /// [`ContactFlags::HAS_PRESSURE`] and zeros the field.
    pub fn with_pressure(mut self, pressure: f64) -> Self {
        set_pressure_field(&mut self.0.flags, &mut self.0.pressure, pressure);
        self
    }

    /// Sets or clears [`ContactFlags::FW_PALM`].
    pub fn with_fw_palm(mut self, is_palm: bool) -> Self {
        set_fw_palm_flag(&mut self.0.flags, is_palm);
        self
    }

    pub fn id(&self) -> i32 {
        self.0.id
    }

    pub fn state(&self) -> ContactState {
        ContactState::from_raw(self.0.state)
    }

    pub fn flags(&self) -> ContactFlags {
        ContactFlags::from_bits(self.0.flags)
    }

    pub fn x_mm(&self) -> f64 {
        self.0.x_mm
    }

    pub fn y_mm(&self) -> f64 {
        self.0.y_mm
    }

    pub fn size(&self) -> Option<f64> {
        self.flags()
            .contains(ContactFlags::HAS_SIZE)
            .then_some(self.0.size)
    }

    pub fn major_mm(&self) -> Option<f64> {
        self.flags()
            .contains(ContactFlags::HAS_ELLIPSE)
            .then_some(self.0.major_mm)
    }

    pub fn minor_mm(&self) -> Option<f64> {
        self.flags()
            .contains(ContactFlags::HAS_ELLIPSE)
            .then_some(self.0.minor_mm)
    }

    pub fn orientation_rad(&self) -> Option<f64> {
        self.flags()
            .contains(ContactFlags::HAS_ORIENTATION)
            .then_some(self.0.orientation_rad)
    }

    pub fn pressure(&self) -> Option<f64> {
        self.flags()
            .contains(ContactFlags::HAS_PRESSURE)
            .then_some(self.0.pressure)
    }

    pub fn is_fw_palm(&self) -> bool {
        self.flags().contains(ContactFlags::FW_PALM)
    }
}

/// Why the engine is requesting async hardware telemetry for a contact.
#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum TelemetryReason {
    TapVerify = sys::TPP_TELEMETRY_REASON_TAP_VERIFY,
    PalmVerify = sys::TPP_TELEMETRY_REASON_PALM_VERIFY,
}

impl TelemetryReason {
    fn from_raw(v: u32) -> Option<Self> {
        match v {
            sys::TPP_TELEMETRY_REASON_TAP_VERIFY => Some(Self::TapVerify),
            sys::TPP_TELEMETRY_REASON_PALM_VERIFY => Some(Self::PalmVerify),
            _ => None,
        }
    }
}

/// One unverified contact that an optional hardware assist driver may measure.
#[derive(Debug, Copy, Clone, PartialEq)]
#[repr(transparent)]
pub struct TelemetryTarget(sys::tpp_telemetry_target_t);

impl TelemetryTarget {
    /// Wraps a raw C `tpp_telemetry_target_t` snapshot.
    pub const fn from_raw(raw: sys::tpp_telemetry_target_t) -> Self {
        Self(raw)
    }

    pub fn contact_id(&self) -> i32 {
        self.0.contact_id
    }

    pub fn reason(&self) -> Option<TelemetryReason> {
        TelemetryReason::from_raw(self.0.reason)
    }

    pub fn wanted_flags(&self) -> ContactFlags {
        ContactFlags::from_bits(self.0.wanted_flags)
    }

    pub fn x_mm(&self) -> f64 {
        self.0.x_mm
    }

    pub fn y_mm(&self) -> f64 {
        self.0.y_mm
    }

    pub fn touchdown_ns(&self) -> u64 {
        self.0.touchdown_ns
    }

    pub fn deadline_ns(&self) -> u64 {
        self.0.deadline_ns
    }

    pub fn as_raw(&self) -> &sys::tpp_telemetry_target_t {
        &self.0
    }
}

/// Fixed-capacity set of contacts needing async hardware telemetry, returned by
/// [`Engine::telemetry_demand`].
#[derive(Debug, Copy, Clone, PartialEq)]
#[repr(transparent)]
pub struct TelemetryDemand(sys::tpp_telemetry_demand_t);

impl TelemetryDemand {
    pub fn as_raw(&self) -> &sys::tpp_telemetry_demand_t {
        &self.0
    }

    pub fn len(&self) -> usize {
        (self.0.count as usize).min(sys::TPP_MAX_CONTACTS)
    }

    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }

    pub fn targets(&self) -> &[TelemetryTarget] {
        let count = self.len();
        // SAFETY: `TelemetryTarget` is `#[repr(transparent)]` over `tpp_telemetry_target_t`.
        unsafe {
            core::slice::from_raw_parts(
                self.0.targets.as_ptr() as *const TelemetryTarget,
                count,
            )
        }
    }
}

/// Async physical contact telemetry delivered to [`Engine::push_contact_telemetry`].
#[derive(Debug, Copy, Clone, Default, PartialEq)]
#[repr(transparent)]
pub struct ContactTelemetry(sys::tpp_contact_telemetry_t);

impl ContactTelemetry {
    pub const fn from_raw(raw: sys::tpp_contact_telemetry_t) -> Self {
        Self(raw)
    }

    pub fn as_raw(&self) -> &sys::tpp_contact_telemetry_t {
        &self.0
    }

    /// Creates an empty telemetry record for `contact_id` sampled at `sample_time_ns`.
    pub fn new(contact_id: i32, sample_time_ns: u64) -> Self {
        Self(sys::tpp_contact_telemetry_t {
            contact_id,
            flags: 0,
            sample_time_ns,
            major_mm: 0.0,
            minor_mm: 0.0,
            orientation_rad: 0.0,
            pressure: 0.0,
        })
    }

    /// Sets physical contact ellipse axes in millimeters when both are finite and greater than
    /// zero; otherwise clears [`ContactFlags::HAS_ELLIPSE`] and zeros both fields.
    pub fn with_ellipse(mut self, major_mm: f64, minor_mm: f64) -> Self {
        set_ellipse_fields(
            &mut self.0.flags,
            &mut self.0.major_mm,
            &mut self.0.minor_mm,
            major_mm,
            minor_mm,
        );
        self
    }

    /// Sets ellipse major-axis angle in radians when finite; otherwise clears
    /// [`ContactFlags::HAS_ORIENTATION`] and zeros the field.
    pub fn with_orientation(mut self, orientation_rad: f64) -> Self {
        set_orientation_field(
            &mut self.0.flags,
            &mut self.0.orientation_rad,
            orientation_rad,
        );
        self
    }

    /// Sets calibrated contact pressure when finite and non-negative; otherwise clears
    /// [`ContactFlags::HAS_PRESSURE`] and zeros the field.
    pub fn with_pressure(mut self, pressure: f64) -> Self {
        set_pressure_field(&mut self.0.flags, &mut self.0.pressure, pressure);
        self
    }

    /// Sets or clears [`ContactFlags::FW_PALM`].
    pub fn with_fw_palm(mut self, is_palm: bool) -> Self {
        set_fw_palm_flag(&mut self.0.flags, is_palm);
        self
    }

    pub fn contact_id(&self) -> i32 {
        self.0.contact_id
    }

    pub fn flags(&self) -> ContactFlags {
        ContactFlags::from_bits(self.0.flags)
    }

    pub fn sample_time_ns(&self) -> u64 {
        self.0.sample_time_ns
    }

    pub fn major_mm(&self) -> Option<f64> {
        self.flags()
            .contains(ContactFlags::HAS_ELLIPSE)
            .then_some(self.0.major_mm)
    }

    pub fn minor_mm(&self) -> Option<f64> {
        self.flags()
            .contains(ContactFlags::HAS_ELLIPSE)
            .then_some(self.0.minor_mm)
    }

    pub fn orientation_rad(&self) -> Option<f64> {
        self.flags()
            .contains(ContactFlags::HAS_ORIENTATION)
            .then_some(self.0.orientation_rad)
    }

    pub fn pressure(&self) -> Option<f64> {
        self.flags()
            .contains(ContactFlags::HAS_PRESSURE)
            .then_some(self.0.pressure)
    }

    pub fn is_fw_palm(&self) -> bool {
        self.flags().contains(ContactFlags::FW_PALM)
    }
}

/// Active scroll or inertial momentum phase reported by [`Event::Scroll`].
#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq, Default)]
pub enum Phase {
    #[default]
    None = sys::TPP_PHASE_NONE,
    Began = sys::TPP_PHASE_BEGAN,
    Changed = sys::TPP_PHASE_CHANGED,
    Ended = sys::TPP_PHASE_ENDED,
}

impl Phase {
    fn from_raw(v: u32) -> Self {
        match v {
            sys::TPP_PHASE_BEGAN => Self::Began,
            sys::TPP_PHASE_CHANGED => Self::Changed,
            sys::TPP_PHASE_ENDED => Self::Ended,
            _ => Self::None,
        }
    }
}

/// Reason an active or inertial scroll sequence ended in [`Event::ScrollStop`].
#[repr(u32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum ScrollStopReason {
    Natural = sys::TPP_SCROLL_STOP_NATURAL,
    TouchCaught = sys::TPP_SCROLL_STOP_TOUCH_CAUGHT,
    Cancelled = sys::TPP_SCROLL_STOP_CANCELLED,
}

impl ScrollStopReason {
    pub(crate) const fn try_from_raw(v: u32) -> Option<Self> {
        match v {
            sys::TPP_SCROLL_STOP_NATURAL => Some(Self::Natural),
            sys::TPP_SCROLL_STOP_TOUCH_CAUGHT => Some(Self::TouchCaught),
            sys::TPP_SCROLL_STOP_CANCELLED => Some(Self::Cancelled),
            _ => None,
        }
    }

    fn from_raw(v: u32) -> Self {
        match Self::try_from_raw(v) {
            Some(reason) => reason,
            None => Self::Natural,
        }
    }

    /// Returns the canonical lowercase `snake_case` name matching `touchpadphysics-log-fmt.h`.
    pub const fn as_str(self) -> &'static str {
        match self {
            Self::Natural => "natural",
            Self::TouchCaught => "touch_caught",
            Self::Cancelled => "cancelled",
        }
    }
}

impl fmt::Display for ScrollStopReason {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(self.as_str())
    }
}

bitflags_u32! {
    /// Semantic physics flags passed to [`Engine::set_physics_flags`].
    pub struct PhysicsFlags {
        const ALL = sys::TPP_PHYSICS_FLAGS_MASK;
        pub const MOMENTUM_BRAKE = sys::TPP_PHYSICS_FLAG_MOMENTUM_BRAKE;
        pub const FINE_POINTER = sys::TPP_PHYSICS_FLAG_FINE_POINTER;
        pub const FINE_SCROLL = sys::TPP_PHYSICS_FLAG_FINE_SCROLL;
    }
}

/// Output event emitted by [`Engine`] in Wayland logical pixels (`+x` right, `+y` down), except
/// [`Event::GestureSwipeUpdate`] and [`Event::GesturePinchUpdate`], which report physical
/// centroid deltas in millimeters.
#[derive(Debug, Copy, Clone, PartialEq)]
pub enum Event {
    PointerMotion {
        dx: f64,
        dy: f64,
    },
    Button {
        code: u32,
        pressed: bool,
    },
    Scroll {
        dx: f64,
        dy: f64,
        scroll_phase: Phase,
        momentum_phase: Phase,
    },
    ScrollStop {
        reason: ScrollStopReason,
        horizontal: bool,
        vertical: bool,
        suppress_client_fling: bool,
    },
    GestureSwipeBegin {
        fingers: i32,
    },
    GestureSwipeUpdate {
        dx_mm: f64,
        dy_mm: f64,
        fingers: i32,
    },
    GestureSwipeEnd {
        fingers: i32,
        cancelled: bool,
    },
    GesturePinchBegin {
        fingers: i32,
    },
    GesturePinchUpdate {
        dx_mm: f64,
        dy_mm: f64,
        scale: f64,
        rotation_deg: f64,
        fingers: i32,
    },
    GesturePinchEnd {
        fingers: i32,
        cancelled: bool,
    },
}

impl Event {
    /// # Safety
    /// The active union arm of `ev.data` matching `ev.type_` must be validly initialized (in
    /// particular any `bool` field in that arm must hold `0` or `1`).
    unsafe fn from_raw(ev: &sys::tpp_event_t) -> Option<Self> {
        // SAFETY: caller guarantees `ev.data`'s active union arm matches `ev.type_`.
        unsafe {
            match ev.type_ {
                sys::TPP_EVENT_POINTER_MOTION => {
                    let p = ev.data.pointer_motion;
                    Some(Self::PointerMotion { dx: p.dx, dy: p.dy })
                }
                sys::TPP_EVENT_BUTTON => {
                    let b = ev.data.button;
                    Some(Self::Button {
                        code: b.code,
                        pressed: b.pressed,
                    })
                }
                sys::TPP_EVENT_SCROLL => {
                    let s = ev.data.scroll;
                    Some(Self::Scroll {
                        dx: s.dx,
                        dy: s.dy,
                        scroll_phase: Phase::from_raw(s.scroll_phase),
                        momentum_phase: Phase::from_raw(s.momentum_phase),
                    })
                }
                sys::TPP_EVENT_SCROLL_STOP => {
                    let s = ev.data.scroll_stop;
                    Some(Self::ScrollStop {
                        reason: ScrollStopReason::from_raw(s.reason),
                        horizontal: s.horizontal,
                        vertical: s.vertical,
                        suppress_client_fling: s.suppress_client_fling,
                    })
                }
                sys::TPP_EVENT_GESTURE_SWIPE_BEGIN => {
                    let g = ev.data.gesture_swipe_begin;
                    Some(Self::GestureSwipeBegin { fingers: g.fingers })
                }
                sys::TPP_EVENT_GESTURE_SWIPE_UPDATE => {
                    let g = ev.data.gesture_swipe_update;
                    Some(Self::GestureSwipeUpdate {
                        dx_mm: g.dx_mm,
                        dy_mm: g.dy_mm,
                        fingers: g.fingers,
                    })
                }
                sys::TPP_EVENT_GESTURE_SWIPE_END => {
                    let g = ev.data.gesture_swipe_end;
                    Some(Self::GestureSwipeEnd {
                        fingers: g.fingers,
                        cancelled: g.cancelled,
                    })
                }
                sys::TPP_EVENT_GESTURE_PINCH_BEGIN => {
                    let g = ev.data.gesture_pinch_begin;
                    Some(Self::GesturePinchBegin { fingers: g.fingers })
                }
                sys::TPP_EVENT_GESTURE_PINCH_UPDATE => {
                    let g = ev.data.gesture_pinch_update;
                    Some(Self::GesturePinchUpdate {
                        dx_mm: g.dx_mm,
                        dy_mm: g.dy_mm,
                        scale: g.scale,
                        rotation_deg: g.rotation_deg,
                        fingers: g.fingers,
                    })
                }
                sys::TPP_EVENT_GESTURE_PINCH_END => {
                    let g = ev.data.gesture_pinch_end;
                    Some(Self::GesturePinchEnd {
                        fingers: g.fingers,
                        cancelled: g.cancelled,
                    })
                }
                _ => None,
            }
        }
    }
    fn to_raw(self) -> sys::tpp_event_t {
        let mut raw: sys::tpp_event_t = unsafe { core::mem::zeroed() };
        match self {
            Self::PointerMotion { dx, dy } => {
                raw.type_ = sys::TPP_EVENT_POINTER_MOTION;
                raw.data = sys::tpp_event_data_t {
                    pointer_motion: sys::tpp_event_pointer_motion_t { dx, dy },
                };
            }
            Self::Button { code, pressed } => {
                raw.type_ = sys::TPP_EVENT_BUTTON;
                raw.data = sys::tpp_event_data_t {
                    button: sys::tpp_event_button_t { code, pressed },
                };
            }
            Self::Scroll {
                dx,
                dy,
                scroll_phase,
                momentum_phase,
            } => {
                raw.type_ = sys::TPP_EVENT_SCROLL;
                raw.data = sys::tpp_event_data_t {
                    scroll: sys::tpp_event_scroll_t {
                        dx,
                        dy,
                        scroll_phase: scroll_phase as u32,
                        momentum_phase: momentum_phase as u32,
                    },
                };
            }
            Self::ScrollStop {
                reason,
                horizontal,
                vertical,
                suppress_client_fling,
            } => {
                raw.type_ = sys::TPP_EVENT_SCROLL_STOP;
                raw.data = sys::tpp_event_data_t {
                    scroll_stop: sys::tpp_event_scroll_stop_t {
                        reason: reason as u32,
                        horizontal,
                        vertical,
                        suppress_client_fling,
                        reserved: 0,
                    },
                };
            }
            Self::GestureSwipeBegin { fingers } => {
                raw.type_ = sys::TPP_EVENT_GESTURE_SWIPE_BEGIN;
                raw.data = sys::tpp_event_data_t {
                    gesture_swipe_begin: sys::tpp_event_gesture_swipe_begin_t { fingers },
                };
            }
            Self::GestureSwipeUpdate {
                dx_mm,
                dy_mm,
                fingers,
            } => {
                raw.type_ = sys::TPP_EVENT_GESTURE_SWIPE_UPDATE;
                raw.data = sys::tpp_event_data_t {
                    gesture_swipe_update: sys::tpp_event_gesture_swipe_update_t {
                        dx_mm,
                        dy_mm,
                        fingers,
                        reserved: 0,
                    },
                };
            }
            Self::GestureSwipeEnd { fingers, cancelled } => {
                raw.type_ = sys::TPP_EVENT_GESTURE_SWIPE_END;
                raw.data = sys::tpp_event_data_t {
                    gesture_swipe_end: sys::tpp_event_gesture_swipe_end_t { fingers, cancelled },
                };
            }
            Self::GesturePinchBegin { fingers } => {
                raw.type_ = sys::TPP_EVENT_GESTURE_PINCH_BEGIN;
                raw.data = sys::tpp_event_data_t {
                    gesture_pinch_begin: sys::tpp_event_gesture_pinch_begin_t { fingers },
                };
            }
            Self::GesturePinchUpdate {
                dx_mm,
                dy_mm,
                scale,
                rotation_deg,
                fingers,
            } => {
                raw.type_ = sys::TPP_EVENT_GESTURE_PINCH_UPDATE;
                raw.data = sys::tpp_event_data_t {
                    gesture_pinch_update: sys::tpp_event_gesture_pinch_update_t {
                        dx_mm,
                        dy_mm,
                        scale,
                        rotation_deg,
                        fingers,
                        reserved: 0,
                    },
                };
            }
            Self::GesturePinchEnd { fingers, cancelled } => {
                raw.type_ = sys::TPP_EVENT_GESTURE_PINCH_END;
                raw.data = sys::tpp_event_data_t {
                    gesture_pinch_end: sys::tpp_event_gesture_pinch_end_t { fingers, cancelled },
                };
            }
        }
        raw
    }
}

/// Zero-allocation ordered batch of up to 16 events returned by mutating [`Engine`] methods.
#[must_use = "dispatch emitted events and check need_vsync_tick"]
#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct EventBatch {
    events: InlineBuf<Event, { sys::TPP_MAX_EVENTS }>,
    pub overflow: bool,
    pub need_vsync_tick: bool,
}

impl_inline_batch!(
    EventBatch,
    EventBatchIntoIter,
    Event,
    events,
    { sys::TPP_MAX_EVENTS },
    "events"
);

impl EventBatch {
    /// Decodes a raw C [`sys::tpp_event_batch_t`].
    ///
    /// # Safety
    /// For each `ev` in `&raw.events[..min(raw.count, TPP_MAX_EVENTS)]`, the active union arm of
    /// `ev.data` matching `ev.type_` must be validly initialized (in particular any `bool` field
    /// must hold `0` or `1`, as produced by the C library).
    pub unsafe fn from_raw(raw: sys::tpp_event_batch_t) -> Self {
        let count = (raw.count as usize).min(sys::TPP_MAX_EVENTS);
        let mut events = InlineBuf::new();
        for ev in &raw.events[..count] {
            // SAFETY: caller guarantees each event in `..count` has a valid active union arm.
            if let Some(parsed) = unsafe { Event::from_raw(ev) } {
                events.push(parsed);
            }
        }
        Self {
            events,
            overflow: raw.overflow,
            need_vsync_tick: raw.need_vsync_tick,
        }
    }

    /// Encodes this batch into a raw C [`sys::tpp_event_batch_t`].
    pub fn to_raw(&self) -> sys::tpp_event_batch_t {
        let mut raw: sys::tpp_event_batch_t = unsafe { core::mem::zeroed() };
        let slice = self.events.as_slice();
        raw.count = slice.len() as u32;
        raw.overflow = self.overflow;
        raw.need_vsync_tick = self.need_vsync_tick;
        for (dst, &ev) in raw.events.iter_mut().zip(slice.iter()) {
            *dst = ev.to_raw();
        }
        raw
    }
}

/// Stateful touchpad physics engine producing pointer, button, scroll, swipe, and pinch events.
pub struct Engine {
    ptr: NonNull<sys::tpp_engine_t>,
}

// Engine holds all state inside its heap allocation with no shared global mutable state.
unsafe impl Send for Engine {}

impl fmt::Debug for Engine {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("Engine").finish_non_exhaustive()
    }
}

impl Engine {
    /// Creates an engine instance for `dev` and optional `cfg`.
    ///
    /// Passing `None` applies [`Config::default`]. Returns `None` if `dev` fails
    /// [`DeviceInfo::is_valid`] or `cfg` fails [`Config::is_valid`].
    pub fn new(dev: DeviceInfo, cfg: Option<Config>) -> Option<Self> {
        let raw_dev: sys::tpp_device_info_t = dev.into();
        let raw_cfg = cfg.map(sys::tpp_config_t::from);
        let cfg_ptr = raw_cfg
            .as_ref()
            .map_or(core::ptr::null(), |c| c as *const sys::tpp_config_t);
        let ptr = unsafe { sys::tpp_engine_create(&raw_dev, cfg_ptr) };
        NonNull::new(ptr).map(|ptr| Self { ptr })
    }

    unsafe fn collect_batch(fill: impl FnOnce(*mut sys::tpp_event_batch_t)) -> EventBatch {
        let mut raw = MaybeUninit::<sys::tpp_event_batch_t>::uninit();
        fill(raw.as_mut_ptr());
        // SAFETY: `fill` initialized a valid C `tpp_event_batch_t`.
        unsafe { EventBatch::from_raw(raw.assume_init()) }
    }

    /// Updates runtime configuration without resetting active contacts.
    ///
    /// Returns `None` without mutating engine state if [`Config::is_valid`] returns `false`.
    /// Otherwise returns `Some(batch)` containing any cleanup events emitted when changing
    /// `scroll_method` or `multifinger_drag`, or disabling momentum, tap-drag, or pinch stops an
    /// active interaction.
    pub fn set_config(&mut self, cfg: Config) -> Option<EventBatch> {
        let raw_cfg: sys::tpp_config_t = cfg.into();
        let mut raw = MaybeUninit::<sys::tpp_event_batch_t>::uninit();
        let applied =
            unsafe { sys::tpp_engine_set_config(self.ptr.as_ptr(), &raw_cfg, raw.as_mut_ptr()) };
        if !applied {
            return None;
        }
        // SAFETY: `tpp_engine_set_config` initialized `raw` with valid C events.
        Some(unsafe { EventBatch::from_raw(raw.assume_init()) })
    }

    /// Clears all active contacts, buffered frames, tap state, and momentum.
    ///
    /// Call on VT switch, suspend or resume, or `SYN_DROPPED`. Emits button release, cancelled
    /// scroll stop, and cancelled gesture end events for active interactions before clearing state.
    pub fn reset(&mut self) -> EventBatch {
        unsafe {
            Self::collect_batch(|out| {
                sys::tpp_engine_reset(self.ptr.as_ptr(), out);
            })
        }
    }

    /// Records one raw sensor frame on every evdev `SYN_REPORT`.
    ///
    /// When a `SYN_REPORT` frame includes both contacts and physical button transitions, call
    /// `push_contacts` before [`Engine::push_button`]. `t_ns` must use the same monotonic clock
    /// (`CLOCK_MONOTONIC`) as `now_ns` and `target_present_ns` in [`Engine::tick_vsync`]. Pass
    /// `t_ns` for `hw_t_ns` when no separate hardware sensor clock exists. Slices longer than
    /// [`MAX_CONTACTS`] are truncated. Returns `true` while the caller must schedule
    /// [`Engine::tick_vsync`] on each VBlank.
    pub fn push_contacts(&mut self, t_ns: u64, hw_t_ns: u64, contacts: &[Contact]) -> bool {
        let count = contacts.len().min(sys::TPP_MAX_CONTACTS) as i32;
        let ptr = if count == 0 {
            core::ptr::null()
        } else {
            contacts.as_ptr() as *const sys::tpp_contact_t
        };
        unsafe { sys::tpp_push_contacts(self.ptr.as_ptr(), t_ns, hw_t_ns, ptr, count) }
    }

    /// Processes a physical button press or release immediately without waiting for VBlank.
    ///
    /// Flushes the latest pushed contacts so clickfinger routing sees live fingers, and may emit
    /// pointer, scroll, scroll stop, or gesture events ahead of [`Event::Button`].
    pub fn push_button(&mut self, t_ns: u64, phys_btn_code: u32, pressed: bool) -> EventBatch {
        unsafe {
            Self::collect_batch(|out| {
                sys::tpp_push_button(self.ptr.as_ptr(), t_ns, phys_btn_code, pressed, out);
            })
        }
    }

    /// Records a non-modifier key press at monotonic timestamp `t_ns` for disable-while-typing.
    ///
    /// Arms the quiet window for `dwt_timeout_s` without interrupting active drags or scrolls.
    pub fn notify_typing_activity(&mut self, t_ns: u64) {
        unsafe { sys::tpp_notify_typing_activity(self.ptr.as_ptr(), t_ns) };
    }

    /// Updates held semantic physics flags.
    ///
    /// Setting [`PhysicsFlags::MOMENTUM_BRAKE`] cancels active momentum (emitting
    /// [`Event::ScrollStop`] with [`ScrollStopReason::Cancelled`]) and suppresses momentum launch
    /// while held. Setting [`PhysicsFlags::FINE_POINTER`] scales single-finger pointer and
    /// 3/4-finger drag deltas by `fine_pointer_scale`. Setting [`PhysicsFlags::FINE_SCROLL`]
    /// scales active two-finger and edge scroll deltas by `fine_scroll_scale`.
    pub fn set_physics_flags(&mut self, flags: PhysicsFlags) -> EventBatch {
        unsafe {
            Self::collect_batch(|out| {
                sys::tpp_set_physics_flags(self.ptr.as_ptr(), flags.bits(), out);
            })
        }
    }

    /// Cancels active momentum when pointer focus changes or a surface unmaps, emitting
    /// [`Event::ScrollStop`] with [`ScrollStopReason::Cancelled`].
    ///
    /// Leaves active drags held so dragging across windows keeps [`BTN_LEFT`] pressed.
    pub fn notify_focus_changed(&mut self) -> EventBatch {
        unsafe {
            Self::collect_batch(|out| {
                sys::tpp_notify_focus_changed(self.ptr.as_ptr(), out);
            })
        }
    }

    /// Samples buffered contacts at `target_present_ns` and advances momentum by one display frame.
    ///
    /// `target_present_ns` and `now_ns` must share the same monotonic clock (`CLOCK_MONOTONIC`) as
    /// [`Engine::push_contacts`]. Call once per VBlank while [`Engine::need_vsync_tick`] is `true`.
    pub fn tick_vsync(&mut self, target_present_ns: u64, now_ns: u64) -> EventBatch {
        unsafe {
            Self::collect_batch(|out| {
                sys::tpp_tick_vsync(self.ptr.as_ptr(), target_present_ns, now_ns, out);
            })
        }
    }

    /// Returns `true` while contacts are active or buffered, momentum is coasting, or a tap,
    /// button, or drag timer is pending.
    pub fn need_vsync_tick(&self) -> bool {
        unsafe { sys::tpp_need_vsync_tick(self.ptr.as_ptr()) }
    }

    /// Queries which active or pending-tap contacts still need async hardware telemetry.
    pub fn telemetry_demand(&self) -> TelemetryDemand {
        let mut raw = MaybeUninit::<sys::tpp_telemetry_demand_t>::uninit();
        unsafe {
            sys::tpp_engine_telemetry_demand(self.ptr.as_ptr(), raw.as_mut_ptr());
            TelemetryDemand(raw.assume_init())
        }
    }

    /// Reports the attached hardware assist driver's observed p95 latency and margin.
    ///
    /// Pass `(0, 0)` when no hardware assist is attached or when the driver is in error backoff.
    pub fn set_telemetry_latency(&mut self, observed_tail_ns: u64, margin_ns: u64) {
        unsafe {
            sys::tpp_engine_set_telemetry_latency(self.ptr.as_ptr(), observed_tail_ns, margin_ns);
        }
    }

    /// Delivers async contact geometry and pressure telemetry from a hardware assist driver.
    pub fn push_contact_telemetry(&mut self, items: &[ContactTelemetry]) -> EventBatch {
        let count = items.len().min(i32::MAX as usize) as i32;
        let ptr = if count == 0 {
            core::ptr::null()
        } else {
            items.as_ptr() as *const sys::tpp_contact_telemetry_t
        };
        unsafe {
            Self::collect_batch(|out| {
                sys::tpp_push_contact_telemetry(self.ptr.as_ptr(), ptr, count, out);
            })
        }
    }

    /// Configures pull-based structured diagnostic logging (default: [`LogLevel::Off`]).
    pub fn set_log_filter(&mut self, level: LogLevel, subsystems: LogSubsystems) {
        unsafe {
            sys::tpp_engine_set_log_filter(self.ptr.as_ptr(), level as u32, subsystems.bits());
        }
    }

    /// Drains buffered structured log records into a stack-allocated [`LogBatch`].
    pub fn drain_logs(&mut self) -> LogBatch {
        // SAFETY: `tpp_engine_drain_logs` writes at most `cap` initialized C `tpp_log_record_t`
        // values into `out_ptr` and writes the overflow count into `dropped_out`.
        unsafe {
            LogBatch::drain_with(|out_ptr, cap, dropped_out| {
                sys::tpp_engine_drain_logs(self.ptr.as_ptr(), out_ptr, cap, dropped_out)
            })
        }
    }
}

impl Drop for Engine {
    fn drop(&mut self) {
        unsafe { sys::tpp_engine_destroy(self.ptr.as_ptr()) };
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn assert_send<T: Send>() {}

    fn sample_device() -> DeviceInfo {
        DeviceInfo {
            width_mm: 120.0,
            height_mm: 80.0,
            lookback_ns: 0,
            is_clickpad: true,
            x_counts: 0,
            y_counts: 0,
            firmware_deadband_mm: 0.0,
        }
    }

    fn sample_caps() -> EvdevCaps {
        EvdevCaps {
            x_min: 0,
            x_max: 1200,
            x_res: 10,
            y_min: 0,
            y_max: 800,
            y_res: 10,
            num_slots: 5,
            major_min: 0,
            major_max: 400,
            major_res: 10,
            minor_min: 0,
            minor_max: 400,
            minor_res: 10,
            orientation_min: -90,
            orientation_max: 90,
            is_clickpad: true,
            has_touch_major: true,
            has_touch_minor: true,
            has_orientation: true,
            has_distance: false,
            has_tool_type: true,
        }
    }

    #[test]
    fn types_are_send_debug_and_validate_boundaries() {
        assert_send::<Engine>();
        assert_send::<EvdevDecoder>();

        let bad_dev = DeviceInfo {
            width_mm: 0.0,
            ..sample_device()
        };
        assert!(Engine::new(bad_dev, None).is_none());

        let mut eng = Engine::new(sample_device(), None).expect("valid engine");
        assert!(!eng.need_vsync_tick());
        assert_eq!(format!("{eng:?}"), "Engine { .. }");

        let dec = EvdevDecoder::new(sample_caps(), None).expect("valid decoder");
        assert_eq!(format!("{dec:?}"), "EvdevDecoder { .. }");

        let default_cfg = Config::default();
        assert!(default_cfg.is_valid());
        assert_eq!(
            default_cfg.scroll_friction_smooth_tau_s,
            DEFAULT_FRICTION_SMOOTH_TAU_S
        );
        assert_eq!(default_cfg.fine_pointer_scale, DEFAULT_FINE_SCALE);
        assert_eq!(default_cfg.fine_scroll_scale, DEFAULT_FINE_SCALE);

        let min_fine_cfg = Config {
            fine_pointer_scale: MIN_FINE_SCALE,
            fine_scroll_scale: MIN_FINE_SCALE,
            ..default_cfg
        };
        assert!(min_fine_cfg.is_valid());
        let max_fine_cfg = Config {
            fine_pointer_scale: MAX_FINE_SCALE,
            fine_scroll_scale: MAX_FINE_SCALE,
            ..default_cfg
        };
        assert!(max_fine_cfg.is_valid());
        for bad_fine in [
            0.0,
            MIN_FINE_SCALE - 0.01,
            MAX_FINE_SCALE + 0.01,
            -1.0,
            f64::NAN,
            f64::INFINITY,
        ] {
            assert!(!Config {
                fine_pointer_scale: bad_fine,
                ..default_cfg
            }
            .is_valid());
            assert!(!Config {
                fine_scroll_scale: bad_fine,
                ..default_cfg
            }
            .is_valid());
        }

        let zero_friction_cfg = Config {
            scroll_friction_smooth_tau_s: 0.0,
            ..default_cfg
        };
        assert!(zero_friction_cfg.is_valid());

        let max_friction_cfg = Config {
            scroll_friction_smooth_tau_s: MAX_FRICTION_SMOOTH_TAU_S,
            ..default_cfg
        };
        assert!(max_friction_cfg.is_valid());

        for bad_tau in [-0.001, MAX_FRICTION_SMOOTH_TAU_S + 0.001, f64::NAN, f64::INFINITY] {
            let bad_friction = Config {
                scroll_friction_smooth_tau_s: bad_tau,
                ..default_cfg
            };
            assert!(!bad_friction.is_valid());
            assert!(Engine::new(sample_device(), Some(bad_friction)).is_none());
        }

        let bad_scale = Config {
            pointer_scale: 0.0,
            ..default_cfg
        };
        assert!(!bad_scale.is_valid());
        assert!(Engine::new(sample_device(), Some(bad_scale)).is_none());

        let bad_timeout = Config {
            tap_drag_timeout_s: -0.1,
            ..default_cfg
        };
        assert!(!bad_timeout.is_valid());
        assert!(Engine::new(sample_device(), Some(bad_timeout)).is_none());

        let bad_lock_timeout = Config {
            tap_drag_lock_timeout_s: -0.1,
            ..default_cfg
        };
        assert!(!bad_lock_timeout.is_valid());
        assert!(Engine::new(sample_device(), Some(bad_lock_timeout)).is_none());

        let bad_mf_timeout = Config {
            multifinger_drag_timeout_s: -0.1,
            ..default_cfg
        };
        assert!(!bad_mf_timeout.is_valid());
        assert!(Engine::new(sample_device(), Some(bad_mf_timeout)).is_none());

        let bad_deadband = Config {
            scroll_touchdown_mm: MAX_TOUCHDOWN_MM + 0.1,
            ..default_cfg
        };
        assert!(!bad_deadband.is_valid());
        assert!(Engine::new(sample_device(), Some(bad_deadband)).is_none());

        let bad_fw_deadband = DeviceInfo {
            firmware_deadband_mm: MAX_FIRMWARE_DEADBAND_MM + 0.1,
            ..sample_device()
        };
        assert!(!bad_fw_deadband.is_valid());
        assert!(Engine::new(bad_fw_deadband, None).is_none());

        let max_lookback = DeviceInfo {
            lookback_ns: MAX_LOOKBACK_NS,
            ..sample_device()
        };
        assert!(max_lookback.is_valid());

        let bad_lookback = DeviceInfo {
            lookback_ns: MAX_LOOKBACK_NS + 1,
            ..sample_device()
        };
        assert!(!bad_lookback.is_valid());
        assert!(Engine::new(bad_lookback, None).is_none());

        assert!(eng.set_config(bad_scale).is_none());

        let valid_cfg = Config {
            pointer_scale: 1.5,
            fine_pointer_scale: 0.3,
            fine_scroll_scale: 0.5,
            natural_scroll: false,
            multifinger_drag_timeout_s: 0.4,
            pointer_touchdown_mm: 0.45,
            scroll_touchdown_mm: 0.80,
            reversal_cushion_mm: 0.10,
            scroll_friction_smooth_tau_s: 0.025,
            tap_drag_lock: DragLock::Timeout,
            tap_button_map: TapButtonMap::LeftMiddleRight,
            click_method: ClickMethod::ButtonAreas,
            accel_profile: AccelProfile::Flat,
            scroll_method: ScrollMethod::Edge,
            multifinger_drag: MultifingerDrag::ThreeFingers,
            left_handed: true,
            middle_button_emulation: true,
            pinch_enabled: false,
            ..default_cfg
        };
        assert!(default_cfg.pinch_enabled);
        assert!(valid_cfg.is_valid());
        let roundtrip_cfg: Config = sys::tpp_config_t::from(valid_cfg).into();
        assert_eq!(roundtrip_cfg, valid_cfg);
        let valid_batch = eng.set_config(valid_cfg).expect("valid config");
        assert!(valid_batch.is_empty());
        assert!(!valid_batch.need_vsync_tick);
    }

    #[test]
    fn enums_physics_flags_and_inline_batch_contract() {
        assert_eq!(MAX_CONTACTS, sys::TPP_MAX_CONTACTS);

        let all_states = [
            ContactState::NotTouching,
            ContactState::StartInRange,
            ContactState::Hover,
            ContactState::MakeTouch,
            ContactState::Touching,
            ContactState::BreakTouch,
        ];
        for state in all_states {
            let bare = Contact::new(1, state, 10.0, 20.0);
            assert_eq!(bare.id(), 1);
            assert_eq!(bare.state(), state);
            assert_eq!(bare.x_mm(), 10.0);
            assert_eq!(bare.y_mm(), 20.0);
            assert_eq!(bare.size(), None);
            assert_eq!(bare.flags(), ContactFlags::NONE);

            let c = bare.with_size(0.5);
            assert_eq!(c.size(), Some(0.5));
            assert!(c.flags().contains(ContactFlags::HAS_SIZE));
        }

        // Contact builder validation: valid values populate flags; invalid values clear and zero.
        let valid_c = Contact::new(7, ContactState::Touching, 12.0, 18.0)
            .with_size(1.2)
            .with_ellipse(9.5, 6.2)
            .with_orientation(0.4)
            .with_pressure(0.8)
            .with_fw_palm(true);
        assert_eq!(valid_c.size(), Some(1.2));
        assert_eq!(valid_c.major_mm(), Some(9.5));
        assert_eq!(valid_c.minor_mm(), Some(6.2));
        assert_eq!(valid_c.orientation_rad(), Some(0.4));
        assert_eq!(valid_c.pressure(), Some(0.8));
        assert!(valid_c.is_fw_palm());

        let cleared_c = valid_c
            .with_size(0.0)
            .with_ellipse(f64::NAN, 5.0)
            .with_orientation(f64::INFINITY)
            .with_pressure(-0.1)
            .with_fw_palm(false);
        assert_eq!(cleared_c.flags(), ContactFlags::NONE);
        assert_eq!(cleared_c.size(), None);
        assert_eq!(cleared_c.major_mm(), None);
        assert_eq!(cleared_c.minor_mm(), None);
        assert_eq!(cleared_c.orientation_rad(), None);
        assert_eq!(cleared_c.pressure(), None);
        assert!(!cleared_c.is_fw_palm());
        assert_eq!(cleared_c.with_pressure(0.0).pressure(), Some(0.0));

        // ContactTelemetry builder validation and Option<f64> accessors.
        let valid_tel = ContactTelemetry::new(7, 500)
            .with_ellipse(24.0, 14.0)
            .with_orientation(-0.25)
            .with_pressure(0.35)
            .with_fw_palm(true);
        assert_eq!(valid_tel.contact_id(), 7);
        assert_eq!(valid_tel.sample_time_ns(), 500);
        assert_eq!(valid_tel.major_mm(), Some(24.0));
        assert_eq!(valid_tel.minor_mm(), Some(14.0));
        assert_eq!(valid_tel.orientation_rad(), Some(-0.25));
        assert_eq!(valid_tel.pressure(), Some(0.35));
        assert!(valid_tel.is_fw_palm());
        assert!(!valid_tel.flags().contains(ContactFlags::HAS_SIZE));

        let cleared_tel = valid_tel
            .with_ellipse(10.0, 0.0)
            .with_orientation(f64::NAN)
            .with_pressure(f64::NEG_INFINITY)
            .with_fw_palm(false);
        assert_eq!(cleared_tel.flags(), ContactFlags::NONE);
        assert_eq!(cleared_tel.major_mm(), None);
        assert_eq!(cleared_tel.minor_mm(), None);
        assert_eq!(cleared_tel.orientation_rad(), None);
        assert_eq!(cleared_tel.pressure(), None);
        assert!(!cleared_tel.is_fw_palm());
        assert_eq!(ContactState::from_raw(u32::MAX), ContactState::NotTouching);
        assert_eq!(ContactState::from_raw(99), ContactState::NotTouching);

        assert_eq!(DragLock::default(), DragLock::None);
        assert_eq!(DragLock::from_raw(DragLock::None as u32), DragLock::None);
        assert_eq!(
            DragLock::from_raw(DragLock::Timeout as u32),
            DragLock::Timeout
        );
        assert_eq!(
            DragLock::from_raw(DragLock::Sticky as u32),
            DragLock::Sticky
        );
        assert_eq!(DragLock::from_raw(99), DragLock::None);

        assert_eq!(TapButtonMap::default(), TapButtonMap::LeftRightMiddle);
        assert_eq!(
            TapButtonMap::from_raw(TapButtonMap::LeftRightMiddle as u32),
            TapButtonMap::LeftRightMiddle
        );
        assert_eq!(
            TapButtonMap::from_raw(TapButtonMap::LeftMiddleRight as u32),
            TapButtonMap::LeftMiddleRight
        );
        assert_eq!(TapButtonMap::from_raw(99), TapButtonMap::LeftRightMiddle);

        assert_eq!(ClickMethod::default(), ClickMethod::Clickfinger);
        assert_eq!(
            ClickMethod::from_raw(ClickMethod::Clickfinger as u32),
            ClickMethod::Clickfinger
        );
        assert_eq!(
            ClickMethod::from_raw(ClickMethod::ButtonAreas as u32),
            ClickMethod::ButtonAreas
        );
        assert_eq!(
            ClickMethod::from_raw(ClickMethod::None as u32),
            ClickMethod::None
        );
        assert_eq!(ClickMethod::from_raw(99), ClickMethod::Clickfinger);

        assert_eq!(AccelProfile::default(), AccelProfile::Adaptive);
        assert_eq!(
            AccelProfile::from_raw(AccelProfile::Adaptive as u32),
            AccelProfile::Adaptive
        );
        assert_eq!(
            AccelProfile::from_raw(AccelProfile::Flat as u32),
            AccelProfile::Flat
        );
        assert_eq!(AccelProfile::from_raw(99), AccelProfile::Adaptive);

        assert_eq!(ScrollMethod::default(), ScrollMethod::TwoFinger);
        assert_eq!(
            ScrollMethod::from_raw(ScrollMethod::TwoFinger as u32),
            ScrollMethod::TwoFinger
        );
        assert_eq!(
            ScrollMethod::from_raw(ScrollMethod::Edge as u32),
            ScrollMethod::Edge
        );
        assert_eq!(
            ScrollMethod::from_raw(ScrollMethod::None as u32),
            ScrollMethod::None
        );
        assert_eq!(ScrollMethod::from_raw(99), ScrollMethod::TwoFinger);

        assert_eq!(MultifingerDrag::default(), MultifingerDrag::None);
        assert_eq!(
            MultifingerDrag::from_raw(MultifingerDrag::None as u32),
            MultifingerDrag::None
        );
        assert_eq!(
            MultifingerDrag::from_raw(MultifingerDrag::ThreeFingers as u32),
            MultifingerDrag::ThreeFingers
        );
        assert_eq!(
            MultifingerDrag::from_raw(MultifingerDrag::FourFingers as u32),
            MultifingerDrag::FourFingers
        );
        assert_eq!(MultifingerDrag::from_raw(99), MultifingerDrag::None);

        assert_eq!(Phase::from_raw(Phase::None as u32), Phase::None);
        assert_eq!(Phase::from_raw(Phase::Began as u32), Phase::Began);
        assert_eq!(Phase::from_raw(Phase::Changed as u32), Phase::Changed);
        assert_eq!(Phase::from_raw(Phase::Ended as u32), Phase::Ended);
        assert_eq!(Phase::from_raw(99), Phase::None);

        assert_eq!(ScrollStopReason::Natural as u32, sys::TPP_SCROLL_STOP_NATURAL);
        assert_eq!(
            ScrollStopReason::TouchCaught as u32,
            sys::TPP_SCROLL_STOP_TOUCH_CAUGHT
        );
        assert_eq!(
            ScrollStopReason::Cancelled as u32,
            sys::TPP_SCROLL_STOP_CANCELLED
        );
        assert_eq!(
            ScrollStopReason::from_raw(sys::TPP_SCROLL_STOP_NATURAL),
            ScrollStopReason::Natural
        );
        assert_eq!(
            ScrollStopReason::from_raw(sys::TPP_SCROLL_STOP_TOUCH_CAUGHT),
            ScrollStopReason::TouchCaught
        );
        assert_eq!(
            ScrollStopReason::from_raw(sys::TPP_SCROLL_STOP_CANCELLED),
            ScrollStopReason::Cancelled
        );
        assert_eq!(ScrollStopReason::from_raw(99), ScrollStopReason::Natural);
        assert_eq!(
            ScrollStopReason::try_from_raw(sys::TPP_SCROLL_STOP_NATURAL),
            Some(ScrollStopReason::Natural)
        );
        assert_eq!(
            ScrollStopReason::try_from_raw(sys::TPP_SCROLL_STOP_TOUCH_CAUGHT),
            Some(ScrollStopReason::TouchCaught)
        );
        assert_eq!(
            ScrollStopReason::try_from_raw(sys::TPP_SCROLL_STOP_CANCELLED),
            Some(ScrollStopReason::Cancelled)
        );
        assert_eq!(ScrollStopReason::try_from_raw(99), None);
        assert_eq!(ScrollStopReason::Natural.as_str(), "natural");
        assert_eq!(ScrollStopReason::TouchCaught.as_str(), "touch_caught");
        assert_eq!(ScrollStopReason::Cancelled.as_str(), "cancelled");
        assert_eq!(ScrollStopReason::TouchCaught.to_string(), "touch_caught");

        assert_eq!(PhysicsFlags::default(), PhysicsFlags::NONE);
        assert!(PhysicsFlags::NONE.is_empty());
        assert_eq!(PhysicsFlags::NONE.bits(), 0);
        assert_eq!(PhysicsFlags::from_bits(u32::MAX), PhysicsFlags::ALL);
        assert_eq!(!PhysicsFlags::NONE, PhysicsFlags::ALL);

        let mut flags = PhysicsFlags::FINE_POINTER;
        flags |= PhysicsFlags::MOMENTUM_BRAKE;
        assert_eq!(flags, PhysicsFlags::FINE_POINTER | PhysicsFlags::MOMENTUM_BRAKE);
        assert!(!flags.is_empty());
        assert!(flags.contains(PhysicsFlags::FINE_POINTER));
        assert!(flags.contains(PhysicsFlags::MOMENTUM_BRAKE));
        assert_eq!(flags & PhysicsFlags::MOMENTUM_BRAKE, PhysicsFlags::MOMENTUM_BRAKE);
        assert_eq!(flags & PhysicsFlags::FINE_SCROLL, PhysicsFlags::NONE);
        assert_eq!(
            flags.bits(),
            sys::TPP_PHYSICS_FLAG_FINE_POINTER | sys::TPP_PHYSICS_FLAG_MOMENTUM_BRAKE
        );
        assert_eq!(!!flags, flags);
        assert_eq!(flags | !flags, PhysicsFlags::ALL);
        flags &= !PhysicsFlags::MOMENTUM_BRAKE;
        assert_eq!(flags, PhysicsFlags::FINE_POINTER);

        assert_eq!(ContactFlags::from_bits(u32::MAX), ContactFlags::ALL);
        assert_eq!(!ContactFlags::NONE, ContactFlags::ALL);
        let mut cflags = ContactFlags::HAS_ELLIPSE | ContactFlags::FW_PALM;
        assert_eq!(!!cflags, cflags);
        cflags &= !ContactFlags::FW_PALM;
        assert_eq!(cflags, ContactFlags::HAS_ELLIPSE);

        assert_eq!(
            TelemetryReason::from_raw(sys::TPP_TELEMETRY_REASON_TAP_VERIFY),
            Some(TelemetryReason::TapVerify)
        );
        assert_eq!(
            TelemetryReason::from_raw(sys::TPP_TELEMETRY_REASON_PALM_VERIFY),
            Some(TelemetryReason::PalmVerify)
        );
        assert_eq!(TelemetryReason::from_raw(0), None);
        assert_eq!(TelemetryReason::from_raw(99), None);

        let mut raw = sys::tpp_event_batch_t {
            count: 5,
            overflow: true,
            need_vsync_tick: true,
            reserved: 0,
            events: [sys::tpp_event_t {
                type_: 0,
                reserved: 0,
                data: sys::tpp_event_data_t {
                    pointer_motion: sys::tpp_event_pointer_motion_t::default(),
                },
            }; sys::TPP_MAX_EVENTS],
        };
        raw.events[0] = sys::tpp_event_t {
            type_: sys::TPP_EVENT_POINTER_MOTION,
            reserved: 0,
            data: sys::tpp_event_data_t {
                pointer_motion: sys::tpp_event_pointer_motion_t { dx: 3.0, dy: -2.0 },
            },
        };
        raw.events[1] = sys::tpp_event_t {
            type_: sys::TPP_EVENT_BUTTON,
            reserved: 0,
            data: sys::tpp_event_data_t {
                button: sys::tpp_event_button_t {
                    code: BTN_LEFT,
                    pressed: true,
                },
            },
        };
        raw.events[2] = sys::tpp_event_t {
            type_: sys::TPP_EVENT_GESTURE_PINCH_BEGIN,
            reserved: 0,
            data: sys::tpp_event_data_t {
                gesture_pinch_begin: sys::tpp_event_gesture_pinch_begin_t { fingers: 2 },
            },
        };
        raw.events[3] = sys::tpp_event_t {
            type_: sys::TPP_EVENT_GESTURE_PINCH_UPDATE,
            reserved: 0,
            data: sys::tpp_event_data_t {
                gesture_pinch_update: sys::tpp_event_gesture_pinch_update_t {
                    dx_mm: 1.5,
                    dy_mm: -0.5,
                    scale: 1.25,
                    rotation_deg: 12.0,
                    fingers: 2,
                    reserved: 0,
                },
            },
        };
        raw.events[4] = sys::tpp_event_t {
            type_: sys::TPP_EVENT_GESTURE_PINCH_END,
            reserved: 0,
            data: sys::tpp_event_data_t {
                gesture_pinch_end: sys::tpp_event_gesture_pinch_end_t {
                    fingers: 2,
                    cancelled: true,
                },
            },
        };

        // SAFETY: all 5 populated events have validly initialized active union arms.
        let batch = unsafe { EventBatch::from_raw(raw) };
        let copied = batch;
        assert_eq!(copied, batch);
        assert!(batch.overflow);
        assert!(batch.need_vsync_tick);
        assert_eq!(batch.len(), 5);
        assert!(!batch.is_empty());
        assert_eq!(
            batch.as_ref(),
            &[
                Event::PointerMotion { dx: 3.0, dy: -2.0 },
                Event::Button {
                    code: BTN_LEFT,
                    pressed: true,
                },
                Event::GesturePinchBegin { fingers: 2 },
                Event::GesturePinchUpdate {
                    dx_mm: 1.5,
                    dy_mm: -0.5,
                    scale: 1.25,
                    rotation_deg: 12.0,
                    fingers: 2,
                },
                Event::GesturePinchEnd {
                    fingers: 2,
                    cancelled: true,
                },
            ]
        );
        assert_eq!(batch.iter().count(), 5);
        assert_eq!((&batch).into_iter().count(), 5);

        let mut iter = batch.into_iter();
        assert_eq!(iter.len(), 5);
        assert_eq!(iter.next(), Some(Event::PointerMotion { dx: 3.0, dy: -2.0 }));
        assert_eq!(iter.len(), 4);
        assert_eq!(
            iter.next(),
            Some(Event::Button {
                code: BTN_LEFT,
                pressed: true,
            })
        );
        assert_eq!(iter.next(), Some(Event::GesturePinchBegin { fingers: 2 }));
        assert_eq!(
            iter.next(),
            Some(Event::GesturePinchUpdate {
                dx_mm: 1.5,
                dy_mm: -0.5,
                scale: 1.25,
                rotation_deg: 12.0,
                fingers: 2,
            })
        );
        assert_eq!(
            iter.next(),
            Some(Event::GesturePinchEnd {
                fingers: 2,
                cancelled: true,
            })
        );
        assert_eq!(iter.len(), 0);
        assert_eq!(iter.next(), None);
    }

    #[test]
    fn engine_ffi_covers_all_methods_and_event_variants() {
        let mut eng = Engine::new(sample_device(), None).expect("valid engine");
        let sensor_dt = 7_000_000u64;
        let vsync_dt = 16_000_000u64;

        let mut saw_pointer = false;
        let mut saw_button = false;
        let mut saw_scroll = false;
        let mut saw_scroll_stop = false;
        let mut saw_swipe_begin = false;
        let mut saw_swipe_update = false;
        let mut saw_swipe_end = false;

        let mut observe = |batch: EventBatch| {
            for ev in batch {
                match ev {
                    Event::PointerMotion { .. } => saw_pointer = true,
                    Event::Button { .. } => saw_button = true,
                    Event::Scroll { .. } => saw_scroll = true,
                    Event::ScrollStop { .. } => saw_scroll_stop = true,
                    Event::GestureSwipeBegin { fingers: 3 } => saw_swipe_begin = true,
                    Event::GestureSwipeUpdate { fingers: 3, .. } => saw_swipe_update = true,
                    Event::GestureSwipeEnd { fingers: 3, .. } => saw_swipe_end = true,
                    _ => {}
                }
            }
        };

        // 1. PointerMotion via 1-finger drag + Button via push_button.
        let mut t = 1_000_000_000u64;
        for k in 0..8u64 {
            let st = if k == 0 {
                ContactState::MakeTouch
            } else {
                ContactState::Touching
            };
            let ts = t + k * sensor_dt;
            eng.push_contacts(
                ts,
                ts,
                &[Contact::new(1, st, 40.0 + k as f64 * 2.0, 40.0).with_size(0.5)],
            );
        }
        let mut v = t + vsync_dt;
        for _ in 0..5 {
            observe(eng.tick_vsync(v, v));
            v += vsync_dt;
        }
        observe(eng.push_button(v, BTN_LEFT, true));
        observe(eng.push_button(v + 1_000_000, BTN_LEFT, false));
        eng.push_contacts(v + 2_000_000, v + 2_000_000, &[]);
        observe(eng.reset());

        // 2. Scroll + ScrollStop via 2-finger flick, typing hook, modifiers, and focus change.
        t = 2_000_000_000u64;
        for k in 0..15u64 {
            let st = if k == 0 {
                ContactState::MakeTouch
            } else {
                ContactState::Touching
            };
            let ts = t + k * sensor_dt;
            let y = 10.0 + k as f64 * 1.4;
            eng.push_contacts(
                ts,
                ts,
                &[
                    Contact::new(10, st, 50.0, y).with_size(0.5),
                    Contact::new(11, st, 68.0, y).with_size(0.5),
                ],
            );
        }
        let lift_t = t + 15 * sensor_dt;
        eng.push_contacts(lift_t, lift_t, &[]);
        v = t + vsync_dt;
        while v <= lift_t + 3 * vsync_dt {
            observe(eng.tick_vsync(v, v));
            v += vsync_dt;
        }
        assert!(eng.need_vsync_tick());
        eng.notify_typing_activity(v);
        observe(eng.set_physics_flags(PhysicsFlags::FINE_POINTER | PhysicsFlags::FINE_SCROLL));
        assert!(eng.need_vsync_tick());
        observe(eng.set_physics_flags(PhysicsFlags::MOMENTUM_BRAKE));
        assert!(!eng.need_vsync_tick());
        observe(eng.set_physics_flags(PhysicsFlags::NONE));
        observe(eng.notify_focus_changed());
        assert!(!eng.need_vsync_tick());

        // 3. GestureSwipeBegin/Update/End via 3-finger move + set_config + reset.
        let _ = eng.set_config(Config::default()).expect("default config");
        t = 3_000_000_000u64;
        for k in 0..8u64 {
            let st = if k == 0 {
                ContactState::MakeTouch
            } else {
                ContactState::Touching
            };
            let ts = t + k * sensor_dt;
            let x = 30.0 + k as f64 * 2.0;
            eng.push_contacts(
                ts,
                ts,
                &[
                    Contact::new(20, st, x, 40.0).with_size(0.5),
                    Contact::new(21, st, x + 15.0, 40.0).with_size(0.5),
                    Contact::new(22, st, x + 30.0, 40.0).with_size(0.5),
                ],
            );
        }
        v = t + vsync_dt;
        for _ in 0..5 {
            observe(eng.tick_vsync(v, v));
            v += vsync_dt;
        }
        observe(eng.reset());

        assert!(saw_pointer);
        assert!(saw_button);
        assert!(saw_scroll);
        assert!(saw_scroll_stop);
        assert!(saw_swipe_begin);
        assert!(saw_swipe_update);
        assert!(saw_swipe_end);
    }

    #[test]
    fn telemetry_demand_latency_and_push_ffi_roundtrip() {
        let mut eng = Engine::new(sample_device(), None).expect("valid engine");
        eng.set_telemetry_latency(52_000_000, 12_000_000);
        let t0 = 1_000_000_000u64;
        eng.push_contacts(t0, t0, &[Contact::new(42, ContactState::MakeTouch, 60.0, 30.0)]);
        let demand = eng.telemetry_demand();
        assert_eq!(demand.len(), 1);
        assert_eq!(demand.targets()[0].contact_id(), 42);
        assert_eq!(
            demand.targets()[0].reason(),
            Some(TelemetryReason::TapVerify)
        );

        eng.push_contacts(t0 + 22_000_000, t0 + 22_000_000, &[]);
        let _ = eng.tick_vsync(t0 + 36_000_000, t0 + 36_000_000);
        assert!(eng.need_vsync_tick());

        let palm = ContactTelemetry::new(42, t0 + 51_000_000)
            .with_ellipse(26.0, 15.0)
            .with_pressure(0.14);
        assert!(!palm.flags().contains(ContactFlags::HAS_SIZE));
        assert_eq!(
            palm.flags(),
            ContactFlags::HAS_ELLIPSE | ContactFlags::HAS_PRESSURE
        );
        assert_eq!(palm.major_mm(), Some(26.0));
        assert_eq!(palm.minor_mm(), Some(15.0));
        assert_eq!(palm.pressure(), Some(0.14));
        assert_eq!(palm.orientation_rad(), None);
        assert!(!palm.is_fw_palm());
        let batch = eng.push_contact_telemetry(&[palm]);
        assert!(batch.is_empty());
        assert!(!eng.need_vsync_tick());
    }

    #[test]
    fn evdev_decoder_ffi_roundtrip_override_and_sync() {
        let caps = sample_caps();
        let dev = caps.to_device_info();
        assert!((dev.width_mm - 120.0).abs() < 1e-6);
        assert!((dev.height_mm - 80.0).abs() < 1e-6);
        assert_eq!(dev.x_counts, 1200);
        assert_eq!(dev.y_counts, 800);

        let offset_caps = EvdevCaps {
            x_min: -50,
            x_max: 1287,
            x_res: 0,
            y_min: 100,
            y_max: 976,
            y_res: 0,
            ..caps
        };
        let offset_dev = offset_caps.to_device_info();
        assert_eq!(offset_dev.x_counts, 1337);
        assert_eq!(offset_dev.y_counts, 876);

        let mut dec = EvdevDecoder::new(caps, None).expect("valid decoder");
        let t = 1_000_000_000u64;
        assert!(dec.feed(EV_ABS, ABS_MT_SLOT, 0, t).is_none());
        assert!(dec.feed(EV_ABS, ABS_MT_TRACKING_ID, 11, t).is_none());
        assert!(dec.feed(EV_ABS, ABS_MT_POSITION_X, 600, t).is_none());
        assert!(dec.feed(EV_ABS, ABS_MT_POSITION_Y, 200, t).is_none());
        assert!(dec.feed(EV_KEY, BTN_LEFT as u16, 1, t).is_none());
        let frame = dec.feed(EV_SYN, SYN_REPORT, 0, t).expect("SYN_REPORT frame");
        let copied_frame = frame;
        assert_eq!(copied_frame, frame);
        assert_eq!(frame.ev_time_ns, t);
        assert!(!frame.syn_dropped);
        assert_eq!(frame.contacts().len(), 1);
        assert_eq!(frame.contacts()[0].id(), 11);
        assert_eq!(frame.contacts()[0].state(), ContactState::MakeTouch);
        assert!((frame.contacts()[0].x_mm() - 60.0).abs() < 1e-6);
        assert!((frame.contacts()[0].y_mm() - 60.0).abs() < 1e-6);
        assert_eq!(
            frame.buttons(),
            &[EvdevButton {
                t_ns: t,
                code: BTN_LEFT,
                pressed: true,
            }]
        );

        // sync_slot + set_current_slot update state without prior ABS_MT_SLOT events.
        dec.sync_slot(
            1,
            EvdevSlotSync {
                tracking_id: 22,
                raw_x: 300,
                raw_y: 400,
                touch_major: 100,
                touch_minor: 80,
                orientation: 0,
                distance: 0,
                tool_type: MT_TOOL_FINGER,
            },
        );
        dec.set_current_slot(1);
        assert!(dec.feed(EV_ABS, ABS_MT_POSITION_X, 900, t + 1_000).is_none());
        let synced = dec
            .feed(EV_SYN, SYN_REPORT, 0, t + 1_000)
            .expect("synced frame");
        assert!(synced
            .contacts()
            .iter()
            .any(|c| c.id() == 22 && (c.x_mm() - 90.0).abs() < 1e-6));

        // EvdevSlotSync::default() / inactive() clears an active slot rather than creating ID 0.
        assert_eq!(EvdevSlotSync::default(), EvdevSlotSync::inactive());
        assert_eq!(EvdevSlotSync::default().tracking_id, -1);
        dec.sync_slot(1, EvdevSlotSync::default());
        let after_inactive = dec
            .feed(EV_SYN, SYN_REPORT, 0, t + 1_500)
            .expect("post-inactive-sync frame");
        assert!(!after_inactive.contacts().iter().any(|c| c.id() == 22 || c.id() == 0));

        dec.reset();
        let cleared = dec
            .feed(EV_SYN, SYN_REPORT, 0, t + 2_000)
            .expect("post-reset frame");
        assert!(cleared.contacts().is_empty());
        assert!(cleared.buttons().is_empty());

        // Geometry override scales decoded coordinates and validates dimensions.
        let override_dev = DeviceInfo {
            width_mm: 115.0,
            height_mm: 75.0,
            lookback_ns: 0,
            is_clickpad: true,
            x_counts: dev.x_counts,
            y_counts: dev.y_counts,
            firmware_deadband_mm: 0.0,
        };
        let mut override_dec =
            EvdevDecoder::new(caps, Some(override_dev)).expect("valid override decoder");
        assert!(override_dec.feed(EV_ABS, ABS_MT_SLOT, 0, t).is_none());
        assert!(override_dec.feed(EV_ABS, ABS_MT_TRACKING_ID, 12, t).is_none());
        assert!(override_dec.feed(EV_ABS, ABS_MT_POSITION_X, 1200, t).is_none());
        assert!(override_dec.feed(EV_ABS, ABS_MT_POSITION_Y, 0, t).is_none());
        let override_frame = override_dec
            .feed(EV_SYN, SYN_REPORT, 0, t)
            .expect("override frame");
        assert_eq!(override_frame.contacts().len(), 1);
        assert!((override_frame.contacts()[0].x_mm() - 115.0).abs() < 1e-6);
        assert!((override_frame.contacts()[0].y_mm() - 75.0).abs() < 1e-6);

        assert!(EvdevDecoder::new(
            caps,
            Some(DeviceInfo {
                width_mm: 0.0,
                ..override_dev
            })
        )
        .is_none());
        assert!(EvdevDecoder::new(
            caps,
            Some(DeviceInfo {
                height_mm: f64::NAN,
                ..override_dev
            })
        )
        .is_none());
        assert!(EvdevDecoder::new(
            caps,
            Some(DeviceInfo {
                height_mm: f64::INFINITY,
                ..override_dev
            })
        )
        .is_none());
    }

    #[cfg(target_os = "linux")]
    #[test]
    fn linux_evdev_fd_error_mapping() {
        use std::os::fd::AsFd;

        let devnull = std::fs::File::open("/dev/null").expect("open /dev/null");
        let caps = sample_caps();
        let mut dec = EvdevDecoder::new(caps, None).expect("valid decoder");

        let err_caps = evdev_caps_from_fd(devnull.as_fd()).expect_err("non-evdev caps fails");
        assert!(err_caps.raw_os_error().is_some());

        let err_clk =
            evdev_set_monotonic_clock(devnull.as_fd()).expect_err("non-evdev clock fails");
        assert!(err_clk.raw_os_error().is_some());

        let err_sync =
            evdev_sync_from_fd(devnull.as_fd(), &caps, &mut dec).expect_err("non-evdev sync fails");
        assert!(err_sync.raw_os_error().is_some());
    }

    #[test]
    fn structured_log_filter_drain_overflow_and_display() {
        assert_eq!(
            LogSubsystem::Engine.tracing_target(),
            "libtouchpadphysics::engine"
        );
        assert_eq!(
            LogSubsystem::Contacts.tracing_target(),
            "libtouchpadphysics::contacts"
        );
        assert_eq!(
            LogSubsystem::Scroll.tracing_target(),
            "libtouchpadphysics::scroll"
        );
        assert_eq!(LogSubsystem::Tap.tracing_target(), "libtouchpadphysics::tap");
        assert_eq!(
            LogSubsystem::Gesture.tracing_target(),
            "libtouchpadphysics::gesture"
        );
        assert_eq!(
            LogSubsystem::Assist.tracing_target(),
            "libtouchpadphysics::assist"
        );

        let mut eng = Engine::new(sample_device(), None).expect("valid engine");
        let bad_cfg = Config {
            pointer_scale: -1.0,
            ..Config::default()
        };
        assert!(eng.set_config(bad_cfg).is_none());
        assert!(eng.drain_logs().is_empty());

        eng.set_log_filter(LogLevel::Debug, LogSubsystems::ENGINE | LogSubsystems::CONTACTS);
        assert!(eng.set_config(bad_cfg).is_none());
        eng.set_telemetry_latency(95_000_000, 12_000_000);
        let _ = eng.reset();

        let batch = eng.drain_logs();
        assert_eq!(batch.dropped, 0);
        assert_eq!(batch.len(), 3);
        assert_eq!(batch.as_slice()[0].level, LogLevel::Warn);
        assert_eq!(batch.as_slice()[0].subsystem, LogSubsystem::Engine);
        assert_eq!(batch.as_slice()[0].payload, LogPayload::ConfigRejected);
        assert_eq!(batch.as_slice()[0].to_string(), "config_rejected");
        assert!(matches!(
            batch.as_slice()[1].payload,
            LogPayload::TelemetryWindowChanged {
                observed_tail_ns: 95_000_000,
                verify_window_ns: 0,
                failed_open: true,
                ..
            }
        ));
        assert!(batch.as_slice()[1].to_string().contains("failed_open=true"));
        assert_eq!(batch.as_slice()[2].payload, LogPayload::EngineReset);

        // Overflow reports dropped count.
        for _ in 0..(LOG_RING_CAPACITY + 4) {
            assert!(eng.set_config(bad_cfg).is_none());
        }
        let ovf = eng.drain_logs();
        assert_eq!(ovf.len(), LOG_RING_CAPACITY);
        assert_eq!(ovf.dropped, 4);

        // TapCommitted decodes and formats cleanly across immediate and verify-timeout paths.
        let mut tap_cfg = Config::default();
        tap_cfg.tap_drag = false;
        assert!(eng.set_config(tap_cfg).is_some());
        eng.set_log_filter(LogLevel::Debug, LogSubsystems::TAP);
        eng.set_telemetry_latency(40_000_000, 10_000_000);
        eng.notify_typing_activity(100_000_000);
        let c = Contact::new(5, ContactState::MakeTouch, 50.0, 35.0).with_size(0.4);
        let _ = eng.push_contacts(600_000_000, 600_000_000, &[c]);
        let _ = eng.tick_vsync(610_000_000, 610_000_000);
        let _ = eng.push_contacts(620_000_000, 620_000_000, &[]);
        let _ = eng.tick_vsync(630_000_000, 630_000_000);
        let _ = eng.tick_vsync(680_000_000, 680_000_000);

        let tap_logs = eng.drain_logs();
        let committed = tap_logs
            .iter()
            .find(|r| matches!(r.payload, LogPayload::TapCommitted { .. }))
            .expect("expected TapCommitted record");
        assert!(matches!(
            committed.payload,
            LogPayload::TapCommitted {
                commit_path: Some(TapCommitPath::VerifyTimeout),
                button_code: BTN_LEFT,
                fingers: 1,
                verified: false,
                dt_since_key_s: Some(_),
                ..
            }
        ));
        let rendered = committed.to_string();
        assert!(rendered.contains("tap_committed path=verify_timeout"));
        assert!(rendered.contains("verified=false"));
        assert!(rendered.contains("dt_since_key="));

        // TelemetryCleared and ContactPromoted decode and format cleanly.
        eng.set_log_filter(LogLevel::Debug, LogSubsystems::CONTACTS);
        let edge = Contact::new(6, ContactState::MakeTouch, 5.0, 35.0).with_size(0.4);
        let _ = eng.push_contacts(800_000_000, 800_000_000, &[edge]);
        let _ = eng.tick_vsync(810_000_000, 810_000_000);
        let escaped = Contact::new(6, ContactState::Touching, 16.0, 35.0).with_size(0.4);
        let _ = eng.push_contacts(820_000_000, 820_000_000, &[escaped]);
        let _ = eng.tick_vsync(830_000_000, 830_000_000);
        let tel = ContactTelemetry::new(6, 835_000_000)
            .with_ellipse(7.0, 5.0)
            .with_pressure(0.60);
        let _ = eng.push_contact_telemetry(&[tel]);

        let contact_logs = eng.drain_logs();
        let promoted = contact_logs
            .iter()
            .find(|r| matches!(r.payload, LogPayload::ContactPromoted { .. }))
            .expect("expected ContactPromoted record");
        assert!(matches!(
            promoted.payload,
            LogPayload::ContactPromoted {
                reason: Some(ContactPromoteReason::EdgeEscaped),
                ..
            }
        ));
        assert!(promoted.to_string().contains("contact_promoted reason=edge_escaped"));

        let cleared = contact_logs
            .iter()
            .find(|r| matches!(r.payload, LogPayload::TelemetryCleared { .. }))
            .expect("expected TelemetryCleared record");
        assert!(matches!(
            cleared.payload,
            LogPayload::TelemetryCleared {
                has_tap_anchor: true,
                ..
            }
        ));
        assert!(cleared.to_string().contains("telemetry_cleared major=7.00"));
    }

    #[test]
    fn event_batch_and_evdev_frame_raw_roundtrip() {
        let mut raw_batch: sys::tpp_event_batch_t = unsafe { core::mem::zeroed() };
        raw_batch.count = 4;
        raw_batch.overflow = true;
        raw_batch.need_vsync_tick = true;
        raw_batch.events[0] = sys::tpp_event_t {
            type_: sys::TPP_EVENT_POINTER_MOTION,
            reserved: 0,
            data: sys::tpp_event_data_t {
                pointer_motion: sys::tpp_event_pointer_motion_t { dx: 1.5, dy: -2.25 },
            },
        };
        raw_batch.events[1] = sys::tpp_event_t {
            type_: sys::TPP_EVENT_BUTTON,
            reserved: 0,
            data: sys::tpp_event_data_t {
                button: sys::tpp_event_button_t {
                    code: BTN_LEFT,
                    pressed: true,
                },
            },
        };
        raw_batch.events[2] = sys::tpp_event_t {
            type_: sys::TPP_EVENT_SCROLL,
            reserved: 0,
            data: sys::tpp_event_data_t {
                scroll: sys::tpp_event_scroll_t {
                    dx: 0.5,
                    dy: -3.0,
                    scroll_phase: Phase::Changed as u32,
                    momentum_phase: Phase::None as u32,
                },
            },
        };
        raw_batch.events[3] = sys::tpp_event_t {
            type_: sys::TPP_EVENT_GESTURE_PINCH_UPDATE,
            reserved: 0,
            data: sys::tpp_event_data_t {
                gesture_pinch_update: sys::tpp_event_gesture_pinch_update_t {
                    dx_mm: 0.1,
                    dy_mm: 0.2,
                    scale: 1.25,
                    rotation_deg: -5.5,
                    fingers: 2,
                    reserved: 0,
                },
            },
        };

        let decoded = unsafe { EventBatch::from_raw(raw_batch) };
        let reencoded = decoded.to_raw();
        let roundtripped = unsafe { EventBatch::from_raw(reencoded) };
        assert_eq!(roundtripped, decoded);

        let mut raw_frame: sys::tpp_evdev_frame_t = unsafe { core::mem::zeroed() };
        raw_frame.ev_time_ns = 99_000_000;
        raw_frame.syn_dropped = true;
        raw_frame.n_contacts = 1;
        raw_frame.contacts[0] = Contact::new(7, ContactState::MakeTouch, 40.0, 30.0).to_raw();
        raw_frame.n_buttons = 1;
        raw_frame.buttons[0] = sys::tpp_evdev_button_t {
            t_ns: 99_000_000,
            code: BTN_LEFT,
            pressed: true,
            reserved: [0; 3],
        };
        let frame = EvdevFrame::from_raw(raw_frame);
        assert_eq!(frame.ev_time_ns, 99_000_000);
        assert!(frame.syn_dropped);
        assert_eq!(frame.contacts().len(), 1);
        assert_eq!(frame.contacts()[0].id(), 7);
        assert_eq!(frame.buttons().len(), 1);
        assert_eq!(frame.buttons()[0].code, BTN_LEFT);
    }

    #[test]
    fn config_apply_overrides_and_scroll_stop_flag() {
        let mut cfg = Config::default();
        let res = cfg.apply_overrides("multifinger_drag=3_fingers,pointer_touchdown_mm=0.45,bad=1");
        assert_eq!(
            res,
            ConfigOverrideResult {
                applied: 2,
                rejected: 1,
            }
        );
        assert_eq!(cfg.multifinger_drag, MultifingerDrag::ThreeFingers);
        assert!((cfg.pointer_touchdown_mm - 0.45).abs() < 1e-9);
        assert!(cfg.is_valid());

        let nul_res = cfg.apply_overrides("pinch_enabled=false\0");
        assert_eq!(
            nul_res,
            ConfigOverrideResult {
                applied: 0,
                rejected: 1,
            }
        );
        assert!(cfg.pinch_enabled);

        let raw = Event::ScrollStop {
            reason: ScrollStopReason::Natural,
            horizontal: false,
            vertical: true,
            suppress_client_fling: true,
        }
        .to_raw();
        let decoded = unsafe { Event::from_raw(&raw) };
        assert_eq!(
            decoded,
            Some(Event::ScrollStop {
                reason: ScrollStopReason::Natural,
                horizontal: false,
                vertical: true,
                suppress_client_fling: true,
            })
        );
        assert_eq!(GESTURE_PX_PER_MM, 10.0);
    }
}
