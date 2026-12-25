use core::mem::MaybeUninit;
use core::ops::{BitAnd, BitOr, BitOrAssign};
use core::ptr::NonNull;

use touchpadphysics_sys as sys;

pub const BTN_LEFT: u32 = sys::TPP_BTN_LEFT;
pub const BTN_RIGHT: u32 = sys::TPP_BTN_RIGHT;
pub const BTN_MIDDLE: u32 = sys::TPP_BTN_MIDDLE;
pub const DEFAULT_LOOKBACK_NS: u64 = sys::TPP_DEFAULT_LOOKBACK_NS;

pub const EV_SYN: u16 = sys::TPP_EV_SYN;
pub const EV_KEY: u16 = sys::TPP_EV_KEY;
pub const EV_ABS: u16 = sys::TPP_EV_ABS;
pub const SYN_REPORT: u16 = sys::TPP_SYN_REPORT;
pub const SYN_DROPPED: u16 = sys::TPP_SYN_DROPPED;
pub const ABS_MT_SLOT: u16 = sys::TPP_ABS_MT_SLOT;
pub const ABS_MT_TOUCH_MAJOR: u16 = sys::TPP_ABS_MT_TOUCH_MAJOR;
pub const ABS_MT_POSITION_X: u16 = sys::TPP_ABS_MT_POSITION_X;
pub const ABS_MT_POSITION_Y: u16 = sys::TPP_ABS_MT_POSITION_Y;
pub const ABS_MT_TOOL_TYPE: u16 = sys::TPP_ABS_MT_TOOL_TYPE;
pub const ABS_MT_TRACKING_ID: u16 = sys::TPP_ABS_MT_TRACKING_ID;
pub const ABS_MT_DISTANCE: u16 = sys::TPP_ABS_MT_DISTANCE;
pub const MT_TOOL_FINGER: i32 = sys::TPP_MT_TOOL_FINGER;
pub const MT_TOOL_PEN: i32 = sys::TPP_MT_TOOL_PEN;
pub const MT_TOOL_PALM: i32 = sys::TPP_MT_TOOL_PALM;

#[derive(Debug, Copy, Clone, PartialEq)]
pub struct DeviceInfo {
    pub width_mm: f64,
    pub height_mm: f64,
    pub lookback_ns: u64,
    pub is_buttonpad: bool,
}

impl From<DeviceInfo> for sys::tpp_device_info_t {
    fn from(d: DeviceInfo) -> Self {
        Self {
            width_mm: d.width_mm,
            height_mm: d.height_mm,
            lookback_ns: d.lookback_ns,
            is_buttonpad: d.is_buttonpad,
        }
    }
}

impl From<sys::tpp_device_info_t> for DeviceInfo {
    fn from(d: sys::tpp_device_info_t) -> Self {
        Self {
            width_mm: d.width_mm,
            height_mm: d.height_mm,
            lookback_ns: d.lookback_ns,
            is_buttonpad: d.is_buttonpad,
        }
    }
}

#[derive(Debug, Copy, Clone, PartialEq)]
pub struct Config {
    pub pointer_scale: f64,
    pub scroll_scale: f64,
    pub dwt_timeout_s: f64,
    pub tap_drag_timeout_s: f64,
    pub natural_scroll: bool,
    pub tap_to_click: bool,
    pub tap_drag: bool,
    pub momentum_enabled: bool,
    pub disable_while_typing: bool,
}

impl Config {
    pub fn is_valid(&self) -> bool {
        let raw: sys::tpp_config_t = (*self).into();
        unsafe { sys::tpp_config_validate(&raw) }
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
            dwt_timeout_s: c.dwt_timeout_s,
            tap_drag_timeout_s: c.tap_drag_timeout_s,
            natural_scroll: c.natural_scroll,
            tap_to_click: c.tap_to_click,
            tap_drag: c.tap_drag,
            momentum_enabled: c.momentum_enabled,
            disable_while_typing: c.disable_while_typing,
        }
    }
}

impl From<sys::tpp_config_t> for Config {
    fn from(c: sys::tpp_config_t) -> Self {
        Self {
            pointer_scale: c.pointer_scale,
            scroll_scale: c.scroll_scale,
            dwt_timeout_s: c.dwt_timeout_s,
            tap_drag_timeout_s: c.tap_drag_timeout_s,
            natural_scroll: c.natural_scroll,
            tap_to_click: c.tap_to_click,
            tap_drag: c.tap_drag,
            momentum_enabled: c.momentum_enabled,
            disable_while_typing: c.disable_while_typing,
        }
    }
}

#[repr(i32)]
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
    fn from_raw(v: i32) -> Self {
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

#[derive(Debug, Copy, Clone, PartialEq)]
#[repr(transparent)]
pub struct Contact(sys::tpp_contact_t);

impl Contact {
    pub fn new(id: i32, state: ContactState, x_mm: f64, y_mm: f64, size: f64) -> Self {
        Self(sys::tpp_contact_t {
            id,
            state: state as i32,
            x_mm,
            y_mm,
            size,
        })
    }

    pub fn id(&self) -> i32 {
        self.0.id
    }

    pub fn state(&self) -> ContactState {
        ContactState::from_raw(self.0.state)
    }

    pub fn x_mm(&self) -> f64 {
        self.0.x_mm
    }

    pub fn y_mm(&self) -> f64 {
        self.0.y_mm
    }

    pub fn size(&self) -> f64 {
        self.0.size
    }
}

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

#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum ScrollStopReason {
    Natural,
    TouchCaught,
    Cancelled,
}

impl ScrollStopReason {
    fn from_raw(v: u32) -> Self {
        match v {
            sys::TPP_SCROLL_STOP_TOUCH_CAUGHT => Self::TouchCaught,
            sys::TPP_SCROLL_STOP_CANCELLED => Self::Cancelled,
            _ => Self::Natural,
        }
    }
}

#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct Modifiers(u32);

impl Modifiers {
    pub const NONE: Self = Self(sys::TPP_MOD_NONE);
    pub const CTRL: Self = Self(sys::TPP_MOD_CTRL);
    pub const ALT: Self = Self(sys::TPP_MOD_ALT);
    pub const SUPER: Self = Self(sys::TPP_MOD_SUPER);
    pub const SHIFT: Self = Self(sys::TPP_MOD_SHIFT);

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

impl BitOr for Modifiers {
    type Output = Self;

    fn bitor(self, rhs: Self) -> Self::Output {
        Self(self.0 | rhs.0)
    }
}

impl BitOrAssign for Modifiers {
    fn bitor_assign(&mut self, rhs: Self) {
        self.0 |= rhs.0;
    }
}

impl BitAnd for Modifiers {
    type Output = Self;

    fn bitand(self, rhs: Self) -> Self::Output {
        Self(self.0 & rhs.0)
    }
}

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
}

impl Event {
    fn from_raw(ev: &sys::tpp_event_t) -> Option<Self> {
        // SAFETY: `ev.type_` identifies the initialized variant of `ev.data` set by C11 engine.c.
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
                _ => None,
            }
        }
    }
}

#[derive(Debug, Clone, Default, PartialEq)]
pub struct EventBatch {
    pub events: Vec<Event>,
    pub overflow: bool,
    pub need_vsync_tick: bool,
}

impl EventBatch {
    pub fn is_empty(&self) -> bool {
        self.events.is_empty()
    }

    pub fn as_slice(&self) -> &[Event] {
        &self.events
    }
}

impl IntoIterator for EventBatch {
    type Item = Event;
    type IntoIter = std::vec::IntoIter<Event>;

    fn into_iter(self) -> Self::IntoIter {
        self.events.into_iter()
    }
}

impl<'a> IntoIterator for &'a EventBatch {
    type Item = &'a Event;
    type IntoIter = core::slice::Iter<'a, Event>;

    fn into_iter(self) -> Self::IntoIter {
        self.events.iter()
    }
}

impl From<sys::tpp_event_batch_t> for EventBatch {
    fn from(raw: sys::tpp_event_batch_t) -> Self {
        let count = (raw.count as usize).min(sys::TPP_MAX_EVENTS);
        let mut events = Vec::with_capacity(count);
        for ev in &raw.events[..count] {
            if let Some(parsed) = Event::from_raw(ev) {
                events.push(parsed);
            }
        }
        Self {
            events,
            overflow: raw.overflow,
            need_vsync_tick: raw.need_vsync_tick,
        }
    }
}

pub struct Engine {
    ptr: NonNull<sys::tpp_engine_t>,
}

// Engine holds all state inside its heap allocation with no shared global mutable state.
unsafe impl Send for Engine {}

impl Engine {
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
        unsafe { raw.assume_init() }.into()
    }

    pub fn set_config(&mut self, cfg: Config) -> EventBatch {
        let raw_cfg: sys::tpp_config_t = cfg.into();
        unsafe {
            Self::collect_batch(|out| {
                sys::tpp_engine_set_config(self.ptr.as_ptr(), &raw_cfg, out);
            })
        }
    }

    pub fn reset(&mut self) -> EventBatch {
        unsafe {
            Self::collect_batch(|out| {
                sys::tpp_engine_reset(self.ptr.as_ptr(), out);
            })
        }
    }

    pub fn push_contacts(&mut self, t_ns: u64, hw_t_ns: u64, contacts: &[Contact]) -> bool {
        let count = contacts.len().min(sys::TPP_MAX_CONTACTS) as i32;
        let ptr = if count == 0 {
            core::ptr::null()
        } else {
            contacts.as_ptr() as *const sys::tpp_contact_t
        };
        unsafe { sys::tpp_push_contacts(self.ptr.as_ptr(), t_ns, hw_t_ns, ptr, count) }
    }

    pub fn push_button(&mut self, t_ns: u64, phys_btn_code: u32, pressed: bool) -> EventBatch {
        unsafe {
            Self::collect_batch(|out| {
                sys::tpp_push_button(self.ptr.as_ptr(), t_ns, phys_btn_code, pressed, out);
            })
        }
    }

    pub fn notify_typing_activity(&mut self, t_ns: u64) {
        unsafe { sys::tpp_notify_typing_activity(self.ptr.as_ptr(), t_ns) };
    }

    pub fn set_modifiers(&mut self, modifiers: Modifiers) -> EventBatch {
        unsafe {
            Self::collect_batch(|out| {
                sys::tpp_set_modifiers(self.ptr.as_ptr(), modifiers.bits(), out);
            })
        }
    }

    pub fn notify_focus_changed(&mut self) -> EventBatch {
        unsafe {
            Self::collect_batch(|out| {
                sys::tpp_notify_focus_changed(self.ptr.as_ptr(), out);
            })
        }
    }

    pub fn tick_vsync(&mut self, target_present_ns: u64, now_ns: u64) -> EventBatch {
        unsafe {
            Self::collect_batch(|out| {
                sys::tpp_tick_vsync(self.ptr.as_ptr(), target_present_ns, now_ns, out);
            })
        }
    }

    pub fn need_vsync_tick(&self) -> bool {
        unsafe { sys::tpp_need_vsync_tick(self.ptr.as_ptr()) }
    }
}

impl Drop for Engine {
    fn drop(&mut self) {
        unsafe { sys::tpp_engine_destroy(self.ptr.as_ptr()) };
    }
}

#[derive(Debug, Copy, Clone, Default, PartialEq, Eq)]
pub struct EvdevCaps {
    pub x_min: i32,
    pub x_max: i32,
    pub x_res: i32,
    pub y_min: i32,
    pub y_max: i32,
    pub y_res: i32,
    pub num_slots: i32,
    pub major_min: i32,
    pub major_max: i32,
    pub major_res: i32,
    pub is_buttonpad: bool,
    pub has_touch_major: bool,
    pub has_distance: bool,
    pub has_tool_type: bool,
}

impl EvdevCaps {
    pub fn to_device_info(&self) -> DeviceInfo {
        let raw: sys::tpp_evdev_caps_t = (*self).into();
        let mut out = MaybeUninit::<sys::tpp_device_info_t>::uninit();
        unsafe {
            sys::tpp_evdev_caps_to_device_info(&raw, out.as_mut_ptr());
            out.assume_init().into()
        }
    }
}

impl From<EvdevCaps> for sys::tpp_evdev_caps_t {
    fn from(c: EvdevCaps) -> Self {
        Self {
            x_min: c.x_min,
            x_max: c.x_max,
            x_res: c.x_res,
            y_min: c.y_min,
            y_max: c.y_max,
            y_res: c.y_res,
            num_slots: c.num_slots,
            major_min: c.major_min,
            major_max: c.major_max,
            major_res: c.major_res,
            is_buttonpad: c.is_buttonpad,
            has_touch_major: c.has_touch_major,
            has_distance: c.has_distance,
            has_tool_type: c.has_tool_type,
        }
    }
}

impl From<sys::tpp_evdev_caps_t> for EvdevCaps {
    fn from(c: sys::tpp_evdev_caps_t) -> Self {
        Self {
            x_min: c.x_min,
            x_max: c.x_max,
            x_res: c.x_res,
            y_min: c.y_min,
            y_max: c.y_max,
            y_res: c.y_res,
            num_slots: c.num_slots,
            major_min: c.major_min,
            major_max: c.major_max,
            major_res: c.major_res,
            is_buttonpad: c.is_buttonpad,
            has_touch_major: c.has_touch_major,
            has_distance: c.has_distance,
            has_tool_type: c.has_tool_type,
        }
    }
}

#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub struct EvdevButton {
    pub t_ns: u64,
    pub code: u32,
    pub pressed: bool,
}

#[derive(Debug, Clone, PartialEq)]
pub struct EvdevFrame {
    pub ev_time_ns: u64,
    pub hw_t_ns: u64,
    pub syn_dropped: bool,
    pub contacts: Vec<Contact>,
    pub buttons: Vec<EvdevButton>,
}

pub struct EvdevDecoder {
    ptr: NonNull<sys::tpp_evdev_decoder_t>,
}

unsafe impl Send for EvdevDecoder {}

impl EvdevDecoder {
    pub fn new(caps: EvdevCaps, dev: Option<DeviceInfo>) -> Option<Self> {
        let raw_caps: sys::tpp_evdev_caps_t = caps.into();
        let raw_dev = dev.map(sys::tpp_device_info_t::from);
        let dev_ptr = raw_dev
            .as_ref()
            .map_or(core::ptr::null(), |d| d as *const sys::tpp_device_info_t);
        let ptr = unsafe { sys::tpp_evdev_decoder_create(&raw_caps, dev_ptr) };
        NonNull::new(ptr).map(|ptr| Self { ptr })
    }

    pub fn reset(&mut self) {
        unsafe { sys::tpp_evdev_decoder_reset(self.ptr.as_ptr()) };
    }

    pub fn set_current_slot(&mut self, slot: i32) {
        unsafe { sys::tpp_evdev_decoder_set_current_slot(self.ptr.as_ptr(), slot) };
    }

    #[allow(clippy::too_many_arguments)]
    pub fn sync_slot(
        &mut self,
        slot: i32,
        tracking_id: i32,
        raw_x: i32,
        raw_y: i32,
        major: i32,
        distance: i32,
        tool_type: i32,
    ) {
        unsafe {
            sys::tpp_evdev_decoder_sync_slot(
                self.ptr.as_ptr(),
                slot,
                tracking_id,
                raw_x,
                raw_y,
                major,
                distance,
                tool_type,
            );
        }
    }

    pub fn feed(
        &mut self,
        ev_type: u16,
        code: u16,
        value: i32,
        ev_time_ns: u64,
    ) -> Option<EvdevFrame> {
        let mut raw = MaybeUninit::<sys::tpp_evdev_frame_t>::uninit();
        let ready = unsafe {
            sys::tpp_evdev_decoder_feed(
                self.ptr.as_ptr(),
                ev_type,
                code,
                value,
                ev_time_ns,
                raw.as_mut_ptr(),
            )
        };
        if !ready {
            return None;
        }
        let frame = unsafe { raw.assume_init() };
        let n_contacts = (frame.n_contacts.max(0) as usize).min(sys::TPP_MAX_CONTACTS);
        let n_buttons = (frame.n_buttons.max(0) as usize).min(sys::TPP_EVDEV_MAX_BUTTON_EVENTS);

        let contacts = frame.contacts[..n_contacts]
            .iter()
            .copied()
            .map(Contact)
            .collect();
        let buttons = frame.buttons[..n_buttons]
            .iter()
            .map(|b| EvdevButton {
                t_ns: b.t_ns,
                code: b.code,
                pressed: b.pressed,
            })
            .collect();

        Some(EvdevFrame {
            ev_time_ns: frame.ev_time_ns,
            hw_t_ns: frame.hw_t_ns,
            syn_dropped: frame.syn_dropped,
            contacts,
            buttons,
        })
    }
}

impl Drop for EvdevDecoder {
    fn drop(&mut self) {
        unsafe { sys::tpp_evdev_decoder_destroy(self.ptr.as_ptr()) };
    }
}

#[cfg(target_os = "linux")]
pub fn evdev_caps_from_fd(fd: std::os::fd::BorrowedFd<'_>) -> std::io::Result<(EvdevCaps, DeviceInfo)> {
    use std::os::fd::AsRawFd;

    let mut caps = MaybeUninit::<sys::tpp_evdev_caps_t>::uninit();
    let mut dev = MaybeUninit::<sys::tpp_device_info_t>::uninit();
    let rc = unsafe {
        sys::tpp_rust_evdev_caps_from_fd(fd.as_raw_fd(), caps.as_mut_ptr(), dev.as_mut_ptr())
    };
    if rc < 0 {
        return Err(std::io::Error::from_raw_os_error(-rc));
    }
    unsafe { Ok((caps.assume_init().into(), dev.assume_init().into())) }
}

#[cfg(target_os = "linux")]
pub fn evdev_sync_from_fd(
    fd: std::os::fd::BorrowedFd<'_>,
    caps: &EvdevCaps,
    dec: &mut EvdevDecoder,
) -> std::io::Result<()> {
    use std::os::fd::AsRawFd;

    let raw_caps: sys::tpp_evdev_caps_t = (*caps).into();
    let rc = unsafe {
        sys::tpp_rust_evdev_sync_from_fd(fd.as_raw_fd(), &raw_caps, dec.ptr.as_ptr())
    };
    if rc < 0 {
        return Err(std::io::Error::from_raw_os_error(-rc));
    }
    Ok(())
}

#[cfg(target_os = "linux")]
pub fn evdev_set_monotonic_clock(fd: std::os::fd::BorrowedFd<'_>) -> std::io::Result<()> {
    use std::os::fd::AsRawFd;

    let rc = unsafe { sys::tpp_rust_evdev_set_monotonic_clock(fd.as_raw_fd()) };
    if rc < 0 {
        return Err(std::io::Error::from_raw_os_error(-rc));
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn assert_send<T: Send>() {}

    #[test]
    fn types_are_send_and_validate_geometry() {
        assert_send::<Engine>();
        assert_send::<EvdevDecoder>();

        let bad = DeviceInfo {
            width_mm: 0.0,
            height_mm: 80.0,
            lookback_ns: 0,
            is_buttonpad: true,
        };
        assert!(Engine::new(bad, None).is_none());

        let good = DeviceInfo {
            width_mm: 120.0,
            height_mm: 80.0,
            lookback_ns: 0,
            is_buttonpad: true,
        };
        let eng = Engine::new(good, None).expect("valid engine");
        assert!(!eng.need_vsync_tick());

        let default_cfg = Config::default();
        assert!(default_cfg.is_valid());

        let invalid_cfg = Config {
            pointer_scale: 0.0,
            ..default_cfg
        };
        assert!(!invalid_cfg.is_valid());
        assert!(Engine::new(good, Some(invalid_cfg)).is_none());

        let invalid_timeout = Config {
            tap_drag_timeout_s: -0.1,
            ..default_cfg
        };
        assert!(!invalid_timeout.is_valid());
        assert!(Engine::new(good, Some(invalid_timeout)).is_none());
    }

    #[test]
    fn contact_state_roundtrip_and_unknown_fallback() {
        let all = [
            ContactState::NotTouching,
            ContactState::StartInRange,
            ContactState::Hover,
            ContactState::MakeTouch,
            ContactState::Touching,
            ContactState::BreakTouch,
        ];
        for state in all {
            let c = Contact::new(1, state, 10.0, 20.0, 0.5);
            assert_eq!(c.state(), state);
        }
        assert_eq!(ContactState::from_raw(-1), ContactState::NotTouching);
        assert_eq!(ContactState::from_raw(99), ContactState::NotTouching);

        assert_eq!(Phase::from_raw(Phase::None as u32), Phase::None);
        assert_eq!(Phase::from_raw(Phase::Began as u32), Phase::Began);
        assert_eq!(Phase::from_raw(Phase::Changed as u32), Phase::Changed);
        assert_eq!(Phase::from_raw(Phase::Ended as u32), Phase::Ended);
        assert_eq!(Phase::from_raw(99), Phase::None);
    }

    #[test]
    fn evdev_decoder_roundtrip_and_y_flip() {
        let caps = EvdevCaps {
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
            is_buttonpad: true,
            has_touch_major: true,
            has_distance: false,
            has_tool_type: true,
        };
        let dev = caps.to_device_info();
        assert!((dev.width_mm - 120.0).abs() < 1e-6);
        assert!((dev.height_mm - 80.0).abs() < 1e-6);

        let mut dec = EvdevDecoder::new(caps, None).expect("valid decoder");
        let t = 1_000_000_000u64;
        assert!(dec.feed(EV_ABS, ABS_MT_SLOT, 0, t).is_none());
        assert!(dec.feed(EV_ABS, ABS_MT_TRACKING_ID, 11, t).is_none());
        assert!(dec.feed(EV_ABS, ABS_MT_POSITION_X, 600, t).is_none());
        assert!(dec.feed(EV_ABS, ABS_MT_POSITION_Y, 200, t).is_none());
        assert!(dec.feed(EV_KEY, BTN_LEFT as u16, 1, t).is_none());
        let frame = dec.feed(EV_SYN, SYN_REPORT, 0, t).expect("frame on SYN_REPORT");
        assert_eq!(frame.contacts.len(), 1);
        assert_eq!(frame.contacts[0].id(), 11);
        assert_eq!(frame.contacts[0].state(), ContactState::MakeTouch);
        assert!((frame.contacts[0].x_mm() - 60.0).abs() < 1e-6);
        assert!((frame.contacts[0].y_mm() - 60.0).abs() < 1e-6);
        assert_eq!(
            frame.buttons,
            vec![EvdevButton {
                t_ns: t,
                code: BTN_LEFT,
                pressed: true,
            }]
        );

        let override_dev = DeviceInfo {
            width_mm: 115.0,
            height_mm: 75.0,
            lookback_ns: 0,
            is_buttonpad: true,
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
        assert_eq!(override_frame.contacts.len(), 1);
        assert!((override_frame.contacts[0].x_mm() - 115.0).abs() < 1e-6);
        assert!((override_frame.contacts[0].y_mm() - 75.0).abs() < 1e-6);

        let bad_zero = DeviceInfo {
            width_mm: 0.0,
            ..override_dev
        };
        assert!(EvdevDecoder::new(caps, Some(bad_zero)).is_none());

        let bad_nan = DeviceInfo {
            height_mm: f64::NAN,
            ..override_dev
        };
        assert!(EvdevDecoder::new(caps, Some(bad_nan)).is_none());

        let bad_inf = DeviceInfo {
            height_mm: f64::INFINITY,
            ..override_dev
        };
        assert!(EvdevDecoder::new(caps, Some(bad_inf)).is_none());
    }

    #[test]
    fn per_axis_scroll_stop_and_tap_drag() {
        let dev = DeviceInfo {
            width_mm: 120.0,
            height_mm: 80.0,
            lookback_ns: 0,
            is_buttonpad: true,
        };
        let mut eng = Engine::new(dev, None).expect("valid engine");
        let sensor_dt = 7_080_000u64;
        let vsync_dt = 16_682_000u64;
        let t0 = 1_000_000_000u64;

        // Vertical flick -> momentum -> single scroll_stop_y, zero scroll_stop_x.
        let mut events: Vec<(u64, Vec<Contact>)> = Vec::new();
        for k in 0..16u64 {
            let ts = t0 + k * sensor_dt;
            let y = 10.0 + 180.0 * ((ts - t0) as f64 / 1e9);
            let st = if k == 0 { ContactState::MakeTouch } else { ContactState::Touching };
            events.push((
                ts,
                vec![
                    Contact::new(1, st, 55.0, y, 0.6),
                    Contact::new(2, st, 73.0, y, 0.6),
                ],
            ));
        }
        events.push((t0 + 16 * sensor_dt, vec![]));

        let mut ev_i = 0;
        let mut v = t0 + 13_000_000;
        let mut stop_x = 0;
        let mut stop_y = 0;
        let mut saw_delta_before_stop = false;
        for _ in 0..100 {
            while ev_i < events.len() && events[ev_i].0 <= v {
                eng.push_contacts(events[ev_i].0, events[ev_i].0, &events[ev_i].1);
                ev_i += 1;
            }
            let batch = eng.tick_vsync(v, v);
            assert!(!batch.overflow);
            let mut scroll_idx = None;
            let mut stop_idx = None;
            for (idx, ev) in batch.as_slice().iter().enumerate() {
                match *ev {
                    Event::Scroll { momentum_phase: Phase::Ended, dy, .. } if dy > 0.0 => {
                        scroll_idx = Some(idx);
                    }
                    Event::ScrollStop {
                        reason,
                        horizontal,
                        vertical,
                    } => {
                        assert_eq!(reason, ScrollStopReason::Natural);
                        if horizontal {
                            stop_x += 1;
                        }
                        if vertical {
                            stop_y += 1;
                        }
                        stop_idx = Some(idx);
                    }
                    _ => {}
                }
            }
            if let (Some(si), Some(sti)) = (scroll_idx, stop_idx) {
                assert!(si < sti);
                saw_delta_before_stop = true;
            }
            if ev_i >= events.len() && !batch.need_vsync_tick {
                break;
            }
            v += vsync_dt;
        }
        assert_eq!(stop_x, 0);
        assert_eq!(stop_y, 1);
        assert!(saw_delta_before_stop);

        // Tap-and-drag: 1-finger tap presses BTN_LEFT, re-touch holds it during drag, lift releases.
        assert!(eng.reset().is_empty());
        let t1 = 5_000_000_000u64;
        for k in 0..3u64 {
            let st = if k == 0 { ContactState::MakeTouch } else { ContactState::Touching };
            eng.push_contacts(
                t1 + k * sensor_dt,
                t1 + k * sensor_dt,
                &[Contact::new(5, st, 50.0, 40.0, 0.6)],
            );
        }
        eng.push_contacts(t1 + 3 * sensor_dt, t1 + 3 * sensor_dt, &[]);

        let mut tv = t1 + vsync_dt;
        let mut saw_press = false;
        for _ in 0..4 {
            let batch = eng.tick_vsync(tv, tv);
            for ev in &batch {
                if *ev == (Event::Button { code: BTN_LEFT, pressed: true }) {
                    saw_press = true;
                }
            }
            tv += vsync_dt;
        }
        assert!(saw_press);

        let t_re = t1 + 3 * sensor_dt + 80_000_000;
        let mut moved = 0.0;
        for k in 0..12u64 {
            let ts = t_re + k * sensor_dt;
            let st = if k == 0 { ContactState::MakeTouch } else { ContactState::Touching };
            eng.push_contacts(
                ts,
                ts,
                &[Contact::new(6, st, 50.0 + k as f64 * 1.2, 40.0, 0.6)],
            );
            while tv <= ts + vsync_dt {
                let batch = eng.tick_vsync(tv, tv);
                for ev in batch {
                    match ev {
                        Event::Button { .. } => panic!("unexpected button event during drag"),
                        Event::PointerMotion { dx, .. } => moved += dx,
                        _ => {}
                    }
                }
                tv += vsync_dt;
            }
        }
        assert!(moved > 15.0);

        eng.push_contacts(t_re + 12 * sensor_dt, t_re + 12 * sensor_dt, &[]);
        let mut saw_release = false;
        for _ in 0..5 {
            let batch = eng.tick_vsync(tv, tv);
            for ev in batch {
                if ev == (Event::Button { code: BTN_LEFT, pressed: false }) {
                    saw_release = true;
                }
            }
            tv += vsync_dt;
        }
        assert!(saw_release);

        // Quick double-tap with tap_drag=true emits [release, press, release] in one batch.
        let t2 = 8_000_000_000u64;
        for k in 0..3u64 {
            let st = if k == 0 { ContactState::MakeTouch } else { ContactState::Touching };
            eng.push_contacts(
                t2 + k * sensor_dt,
                t2 + k * sensor_dt,
                &[Contact::new(7, st, 55.0, 40.0, 0.6)],
            );
        }
        eng.push_contacts(t2 + 3 * sensor_dt, t2 + 3 * sensor_dt, &[]);
        let mut tv2 = t2 + vsync_dt;
        for _ in 0..4 {
            eng.tick_vsync(tv2, tv2);
            tv2 += vsync_dt;
        }
        let t2_re = t2 + 3 * sensor_dt + 70_000_000;
        for k in 0..3u64 {
            let st = if k == 0 { ContactState::MakeTouch } else { ContactState::Touching };
            eng.push_contacts(
                t2_re + k * sensor_dt,
                t2_re + k * sensor_dt,
                &[Contact::new(8, st, 55.0, 40.0, 0.6)],
            );
        }
        eng.push_contacts(t2_re + 3 * sensor_dt, t2_re + 3 * sensor_dt, &[]);
        let mut saw_double = false;
        for _ in 0..6 {
            let batch = eng.tick_vsync(tv2, tv2);
            let btns: Vec<Event> = batch
                .events
                .iter()
                .copied()
                .filter(|e| matches!(e, Event::Button { .. }))
                .collect();
            if btns.len() == 3 {
                assert_eq!(
                    btns,
                    vec![
                        Event::Button { code: BTN_LEFT, pressed: false },
                        Event::Button { code: BTN_LEFT, pressed: true },
                        Event::Button { code: BTN_LEFT, pressed: false },
                    ]
                );
                assert!(!batch.need_vsync_tick);
                saw_double = true;
                break;
            }
            tv2 += vsync_dt;
        }
        assert!(saw_double);
    }

    #[test]
    fn modifiers_bitmask_and_momentum_cancellation() {
        assert_eq!(Modifiers::default(), Modifiers::NONE);
        assert!(Modifiers::NONE.is_empty());
        assert_eq!(Modifiers::NONE.bits(), 0);

        let mut mods = Modifiers::SHIFT;
        assert!(!mods.is_empty());
        assert!(mods.contains(Modifiers::SHIFT));
        assert!(!mods.contains(Modifiers::CTRL));

        mods |= Modifiers::CTRL;
        assert_eq!(mods, Modifiers::SHIFT | Modifiers::CTRL);
        assert!(mods.contains(Modifiers::SHIFT));
        assert!(mods.contains(Modifiers::CTRL));
        assert_eq!(mods & Modifiers::CTRL, Modifiers::CTRL);
        assert_eq!(mods & Modifiers::ALT, Modifiers::NONE);
        assert_eq!(mods.bits(), sys::TPP_MOD_SHIFT | sys::TPP_MOD_CTRL);

        let dev = DeviceInfo {
            width_mm: 120.0,
            height_mm: 80.0,
            lookback_ns: 0,
            is_buttonpad: true,
        };
        let mut eng = Engine::new(dev, None).expect("valid engine");
        let sensor_dt = 7_080_000u64;
        let vsync_dt = 16_682_000u64;
        let t0 = 1_000_000_000u64;

        let mut events: Vec<(u64, Vec<Contact>)> = Vec::new();
        for k in 0..15u64 {
            let ts = t0 + k * sensor_dt;
            let y = 10.0 + 180.0 * ((ts - t0) as f64 / 1e9);
            let st = if k == 0 {
                ContactState::MakeTouch
            } else {
                ContactState::Touching
            };
            events.push((
                ts,
                vec![
                    Contact::new(1, st, 55.0, y, 0.6),
                    Contact::new(2, st, 73.0, y, 0.6),
                ],
            ));
        }
        let t_lift = t0 + 15 * sensor_dt;
        events.push((t_lift, vec![]));

        let mut ev_i = 0;
        let mut v = t0 + 12_000_000;
        while ev_i < events.len() || v < t_lift + 40_000_000 {
            while ev_i < events.len() && events[ev_i].0 <= v {
                eng.push_contacts(events[ev_i].0, events[ev_i].0, &events[ev_i].1);
                ev_i += 1;
            }
            eng.tick_vsync(v, v);
            v += vsync_dt;
        }
        assert!(eng.need_vsync_tick());

        // Shift does not cancel active momentum.
        let shift_batch = eng.set_modifiers(Modifiers::SHIFT);
        assert!(shift_batch.is_empty());
        assert!(shift_batch.need_vsync_tick);
        let coast_batch = eng.tick_vsync(v, v);
        assert!(coast_batch
            .as_slice()
            .iter()
            .any(|e| matches!(e, Event::Scroll { dy, .. } if *dy > 0.0)));
        assert!(coast_batch.need_vsync_tick);

        // Typing activity does not cancel momentum or alter modifiers.
        eng.notify_typing_activity(v);
        assert!(eng.need_vsync_tick());

        // Ctrl cancels active momentum immediately.
        let ctrl_batch = eng.set_modifiers(Modifiers::SHIFT | Modifiers::CTRL);
        assert!(!ctrl_batch.need_vsync_tick);
        assert_eq!(
            ctrl_batch.as_slice(),
            &[Event::ScrollStop {
                reason: ScrollStopReason::Cancelled,
                horizontal: false,
                vertical: true,
            }]
        );
        assert!(!eng.need_vsync_tick());
    }
}
