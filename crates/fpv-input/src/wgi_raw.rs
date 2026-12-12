//! Direct Windows.Gaming.Input reader for an RC radio exposed as a USB joystick.
//!
//! gilrs only reports *changes* of a WGI raw controller, so a channel that has not moved since the
//! device was selected stays "unseen", and elements the SDL mapping database remaps (a Taranis has an
//! entry as a gamepad-like device) are folded into stick / trigger names. For the RC input test and the
//! AUX modes we want the plain HID report instead: every axis, every button and every hat the device
//! declares, with its current value, from the first frame on. That is what `GetCurrentReading` gives us.

use crate::radio::{RawChannels, MAX_AXES, MAX_BUTTONS};
use windows::Gaming::Input::{GameControllerSwitchPosition, RawGameController};

pub struct WgiRadio {
    controller: RawGameController,
    pub vendor_id: u16,
    pub product_id: u16,
    pub axis_count: usize,
    pub button_count: usize,
    pub switch_count: usize,
    axes: Vec<f64>,
    buttons: Vec<bool>,
    switches: Vec<GameControllerSwitchPosition>,
}

fn hat_xy(p: GameControllerSwitchPosition) -> (f32, f32) {
    match p {
        GameControllerSwitchPosition::Up => (0.0, 1.0),
        GameControllerSwitchPosition::Down => (0.0, -1.0),
        GameControllerSwitchPosition::Right => (1.0, 0.0),
        GameControllerSwitchPosition::Left => (-1.0, 0.0),
        GameControllerSwitchPosition::UpLeft => (-1.0, 1.0),
        GameControllerSwitchPosition::UpRight => (1.0, 1.0),
        GameControllerSwitchPosition::DownLeft => (-1.0, -1.0),
        GameControllerSwitchPosition::DownRight => (1.0, -1.0),
        _ => (0.0, 0.0),
    }
}

impl WgiRadio {
    /// Find the raw controller with this USB VID:PID.
    pub fn open(vendor_id: u16, product_id: u16) -> Option<Self> {
        let list = RawGameController::RawGameControllers().ok()?;
        let count = list.Size().ok()?;
        for i in 0..count {
            let Ok(controller) = list.GetAt(i) else { continue };
            let vid = controller.HardwareVendorId().unwrap_or(0);
            let pid = controller.HardwareProductId().unwrap_or(0);
            if vid != vendor_id || pid != product_id {
                continue;
            }
            let axis_count = controller.AxisCount().ok()?.max(0) as usize;
            let button_count = controller.ButtonCount().ok()?.max(0) as usize;
            let switch_count = controller.SwitchCount().ok()?.max(0) as usize;
            return Some(Self {
                controller,
                vendor_id: vid,
                product_id: pid,
                axis_count,
                button_count,
                switch_count,
                axes: vec![0.0; axis_count],
                buttons: vec![false; button_count],
                switches: vec![GameControllerSwitchPosition::default(); switch_count],
            });
        }
        None
    }

    /// "WGI HID 0483:5710 8 axes / 24 buttons / 0 hats", for logs.
    pub fn describe(&self) -> String {
        format!(
            "WGI HID {:04X}:{:04X}: {} axes / {} buttons / {} hats",
            self.vendor_id, self.product_id, self.axis_count, self.button_count, self.switch_count
        )
    }

    /// Current state of every axis (HID report order, CH1 = axis 0, WGI 0..1 -> -1..1), button and hat.
    /// `None` if the device went away.
    pub fn read(&mut self) -> Option<RawChannels> {
        self.controller
            .GetCurrentReading(&mut self.buttons, &mut self.switches, &mut self.axes)
            .ok()?;
        let mut raw = RawChannels::default();
        for (i, v) in self.axes.iter().enumerate().take(MAX_AXES) {
            raw.set_axis(i, (*v as f32) * 2.0 - 1.0);
        }
        for (i, b) in self.buttons.iter().enumerate().take(MAX_BUTTONS) {
            raw.set_button(i, *b);
        }
        // A hat shows as two axes parked at the top so it never shadows a real channel (same as the
        // gilrs path).
        if self.axis_count <= 14 {
            if let Some(p) = self.switches.first() {
                let (x, y) = hat_xy(*p);
                raw.set_axis(14, x);
                raw.set_axis(15, y);
            }
        }
        Some(raw)
    }
}
