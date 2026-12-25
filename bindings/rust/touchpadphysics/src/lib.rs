use core::mem::MaybeUninit;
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

#[derive(Debug, Copy, Clone, PartialEq, Eq, Default)]
pub enum Phase {
    #[default]
    None,
    MayBegin,
    Began,
    Changed,
    Ended,
    Cancelled,
}

impl Phase {
    fn from_raw(v: u32) -> Self {
        match v {
            sys::TPP_PHASE_MAY_BEGIN => Self::MayBegin,
            sys::TPP_PHASE_BEGAN => Self::Began,
            sys::TPP_PHASE_CHANGED => Self::Changed,
            sys::TPP_PHASE_ENDED => Self::Ended,
            sys::TPP_PHASE_CANCELLED => Self::Cancelled,
            _ => Self::None,
        }
    }
}

#[derive(Debug, Copy, Clone, PartialEq, Eq, Default)]
pub enum ButtonAction {
    #[default]
    None,
    Press,
    Release,
    Tap,
}

impl ButtonAction {
    fn from_raw(v: u32) -> Self {
        match v {
            sys::TPP_BTN_PRESS => Self::Press,
            sys::TPP_BTN_RELEASE => Self::Release,
            sys::TPP_BTN_TAP => Self::Tap,
            _ => Self::None,
        }
    }
}

#[derive(Debug, Copy, Clone, Default, PartialEq)]
pub struct Actions {
    pub ptr_dx: f64,
    pub ptr_dy: f64,
    pub scroll_dx: f64,
    pub scroll_dy: f64,
    pub gesture_dx_mm: f64,
    pub gesture_dy_mm: f64,
    pub btn_code: u32,
    pub btn_action: ButtonAction,
    pub scroll_phase: Phase,
    pub momentum_phase: Phase,
    pub gesture_phase: Phase,
    pub gesture_fingers: i32,
    pub scroll_stop_x: bool,
    pub scroll_stop_y: bool,
    pub momentum_caught: bool,
    pub need_vsync_tick: bool,
}

impl From<sys::tpp_actions_t> for Actions {
    fn from(a: sys::tpp_actions_t) -> Self {
        Self {
            ptr_dx: a.ptr_dx,
            ptr_dy: a.ptr_dy,
            scroll_dx: a.scroll_dx,
            scroll_dy: a.scroll_dy,
            gesture_dx_mm: a.gesture_dx_mm,
            gesture_dy_mm: a.gesture_dy_mm,
            btn_code: a.btn_code,
            btn_action: ButtonAction::from_raw(a.btn_action),
            scroll_phase: Phase::from_raw(a.scroll_phase),
            momentum_phase: Phase::from_raw(a.momentum_phase),
            gesture_phase: Phase::from_raw(a.gesture_phase),
            gesture_fingers: a.gesture_fingers,
            scroll_stop_x: a.scroll_stop_x,
            scroll_stop_y: a.scroll_stop_y,
            momentum_caught: a.momentum_caught,
            need_vsync_tick: a.need_vsync_tick,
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

    pub fn set_config(&mut self, cfg: Config) {
        let raw: sys::tpp_config_t = cfg.into();
        unsafe { sys::tpp_engine_set_config(self.ptr.as_ptr(), &raw) };
    }

    pub fn reset(&mut self) {
        unsafe { sys::tpp_engine_reset(self.ptr.as_ptr()) };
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

    pub fn push_button(&mut self, t_ns: u64, phys_btn_code: u32, is_down: bool) -> Actions {
        let mut raw = MaybeUninit::<sys::tpp_actions_t>::uninit();
        unsafe {
            sys::tpp_push_button(
                self.ptr.as_ptr(),
                t_ns,
                phys_btn_code,
                is_down,
                raw.as_mut_ptr(),
            );
            raw.assume_init().into()
        }
    }

    pub fn notify_keyboard(
        &mut self,
        t_ns: u64,
        is_modifier: bool,
        modifiers_held: bool,
    ) -> Actions {
        let mut raw = MaybeUninit::<sys::tpp_actions_t>::uninit();
        unsafe {
            sys::tpp_notify_keyboard(
                self.ptr.as_ptr(),
                t_ns,
                is_modifier,
                modifiers_held,
                raw.as_mut_ptr(),
            );
            raw.assume_init().into()
        }
    }

    pub fn notify_focus_changed(&mut self, t_ns: u64) -> Actions {
        let mut raw = MaybeUninit::<sys::tpp_actions_t>::uninit();
        unsafe {
            sys::tpp_notify_focus_changed(self.ptr.as_ptr(), t_ns, raw.as_mut_ptr());
            raw.assume_init().into()
        }
    }

    pub fn tick_vsync(&mut self, target_present_ns: u64, now_ns: u64) -> Actions {
        let mut raw = MaybeUninit::<sys::tpp_actions_t>::uninit();
        unsafe {
            sys::tpp_tick_vsync(
                self.ptr.as_ptr(),
                target_present_ns,
                now_ns,
                raw.as_mut_ptr(),
            );
            raw.assume_init().into()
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
    pub down: bool,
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
    pub fn new(caps: EvdevCaps) -> Option<Self> {
        let raw: sys::tpp_evdev_caps_t = caps.into();
        let ptr = unsafe { sys::tpp_evdev_decoder_create(&raw) };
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
                down: b.down,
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

        let mut dec = EvdevDecoder::new(caps).expect("valid decoder");
        let t = 1_000_000_000u64;
        assert!(dec.feed(EV_ABS, ABS_MT_SLOT, 0, t).is_none());
        assert!(dec.feed(EV_ABS, ABS_MT_TRACKING_ID, 11, t).is_none());
        assert!(dec.feed(EV_ABS, ABS_MT_POSITION_X, 600, t).is_none());
        assert!(dec.feed(EV_ABS, ABS_MT_POSITION_Y, 200, t).is_none());
        let frame = dec.feed(EV_SYN, SYN_REPORT, 0, t).expect("frame on SYN_REPORT");
        assert_eq!(frame.contacts.len(), 1);
        assert_eq!(frame.contacts[0].id(), 11);
        assert_eq!(frame.contacts[0].state(), ContactState::MakeTouch);
        assert!((frame.contacts[0].x_mm() - 60.0).abs() < 1e-6);
        assert!((frame.contacts[0].y_mm() - 60.0).abs() < 1e-6);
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
        for _ in 0..100 {
            while ev_i < events.len() && events[ev_i].0 <= v {
                eng.push_contacts(events[ev_i].0, events[ev_i].0, &events[ev_i].1);
                ev_i += 1;
            }
            let act = eng.tick_vsync(v, v);
            if act.scroll_stop_x {
                stop_x += 1;
            }
            if act.scroll_stop_y {
                stop_y += 1;
            }
            if ev_i >= events.len() && !act.need_vsync_tick {
                break;
            }
            v += vsync_dt;
        }
        assert_eq!(stop_x, 0);
        assert_eq!(stop_y, 1);

        // Tap-and-drag: 1-finger tap presses BTN_LEFT, re-touch holds it during drag, lift releases.
        eng.reset();
        let t1 = 5_000_000_000u64;
        for k in 0..3u64 {
            let st = if k == 0 { ContactState::MakeTouch } else { ContactState::Touching };
            eng.push_contacts(t1 + k * sensor_dt, t1 + k * sensor_dt, &[Contact::new(5, st, 50.0, 40.0, 0.6)]);
        }
        eng.push_contacts(t1 + 3 * sensor_dt, t1 + 3 * sensor_dt, &[]);

        let mut tv = t1 + vsync_dt;
        let mut saw_press = false;
        for _ in 0..4 {
            let act = eng.tick_vsync(tv, tv);
            if act.btn_code == BTN_LEFT && act.btn_action == ButtonAction::Press {
                saw_press = true;
            }
            tv += vsync_dt;
        }
        assert!(saw_press);

        let t_re = t1 + 3 * sensor_dt + 80_000_000;
        let mut moved = 0.0;
        for k in 0..12u64 {
            let ts = t_re + k * sensor_dt;
            let st = if k == 0 { ContactState::MakeTouch } else { ContactState::Touching };
            eng.push_contacts(ts, ts, &[Contact::new(6, st, 50.0 + k as f64 * 1.2, 40.0, 0.6)]);
            while tv <= ts + vsync_dt {
                let act = eng.tick_vsync(tv, tv);
                assert_eq!(act.btn_action, ButtonAction::None);
                moved += act.ptr_dx;
                tv += vsync_dt;
            }
        }
        assert!(moved > 15.0);

        eng.push_contacts(t_re + 12 * sensor_dt, t_re + 12 * sensor_dt, &[]);
        let mut saw_release = false;
        for _ in 0..5 {
            let act = eng.tick_vsync(tv, tv);
            if act.btn_code == BTN_LEFT && act.btn_action == ButtonAction::Release {
                saw_release = true;
            }
            tv += vsync_dt;
        }
        assert!(saw_release);
    }
}
