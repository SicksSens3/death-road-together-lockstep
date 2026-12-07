//! Who plays whom, the same on every copy (lockstep: everything here runs at the end of the same frame on
//! every copy, from the same game state, so it stays deterministic).
//!
//! The game (build 26825145, its own symbol names):
//!   - player k reads controller `(k - joy_base) mod 4` (`_main_update_joy_base` 0x47d1e0 writes it into
//!     `settings + 0x1b4 * (k + 1) + 0x3c` = 0xa10570 + k * 0x1b4). `joy_base` is a setting
//!     (0xa103a4, settings_v5.data); with it at 0, player k is controller k, which is what we hand out:
//!     player k of the session is fake controller k.
//!   - in a run, `0x9e20e8[k]` is the character player k controls (0: none). The leader is player 0's.
//!     A free player joins by pressing command 9 or 10 (`_human_buddy_join_logic` 0x45d440), which a
//!     controller has no button for by default, so a guest never got a character of their own unless
//!     someone set the buddy to "Player 2" by hand. We do what that join does: `_cycle_set_buddy`
//!     (0x45d1f0; eax = player, edx = 0, ecx = the teammate's character id) with the first teammate at
//!     the location that no player controls (`_team_at_loc` 0x4b48d0, `thing + 0x148` = its character id).
use std::sync::atomic::{AtomicU32, Ordering};

const JOY_BASE: usize = 0xa103a4;
const PLAYER_JOY: usize = 0xa10570; // + k * 0x1b4
const SLOTS: usize = 0x9e20e8;      // [4] the character (thing) each player controls
const UPDATE_JOY_BASE: usize = 0x47d1e0;
const TEAM_COUNT_LOC_EX: usize = 0x4b4830;
const TEAM_AT_LOC: usize = 0x4b48d0;
const CYCLE_SET_BUDDY: usize = 0x45d1f0;

static LAST_LOG: AtomicU32 = AtomicU32::new(u32::MAX);
static FAILED: AtomicU32 = AtomicU32::new(0); // players whose take failed (logged once)

unsafe fn rd(a: usize) -> u32 { std::ptr::read_volatile(a as *const u32) }

/// The character player k controls (a thing pointer; 0 for none).
pub fn slot(k: usize) -> u32 { if k < 4 { unsafe { rd(SLOTS + 4 * k) } } else { 0 } }

/// End of frame n (lockstep, every copy): seats for `players` players.
pub fn frame(n: u32, players: usize) {
    if !crate::lockstep::active() || crate::lockstep::host_keyboard() { return; }
    unsafe {
        // controllers: player k = controller k
        let base = rd(JOY_BASE);
        let joys: Vec<u32> = (0..4).map(|k| rd(PLAYER_JOY + k * 0x1b4)).collect();
        if base != 0 || (0..4).any(|k| joys[k] != k as u32) {
            std::ptr::write_volatile(JOY_BASE as *mut u32, 0);
            let f: unsafe extern "C" fn() = std::mem::transmute(UPDATE_JOY_BASE);
            f();
            crate::log::line(&format!("seats: frame {n}: controllers were base {base} {joys:?}; now player k = controller k"));
        }
        // characters: a guest without one takes the first free teammate (only in a run, like the game's join)
        let team_count: unsafe extern "C" fn(i32, i32) -> i32 = std::mem::transmute(TEAM_COUNT_LOC_EX);
        if team_count(1, 1) <= 0 { return; }
        let team_at: unsafe extern "C" fn(i32, i32) -> i32 = std::mem::transmute(TEAM_AT_LOC);
        for k in 1..players.min(4) {
            if slot(k) != 0 { continue; }
            let owned = |c: i32| (0..4).any(|j| { let t = slot(j); t != 0 && rd(t as usize + 0x148) as i32 == c });
            let Some(c) = (0..4).map(|i| team_at(i, 1)).find(|&c| c >= 0 && !owned(c)) else { continue };
            core::arch::asm!(
                "call {f}",
                f = in(reg) CYCLE_SET_BUDDY,
                inout("eax") k as u32 => _,
                inout("edx") 0u32 => _,
                inout("ecx") c as u32 => _,
                clobber_abi("C"),
            );
            if slot(k) == 0 {
                if FAILED.fetch_or(1 << k, Ordering::Relaxed) & 1 << k == 0 { crate::log::line(&format!("seats: frame {n}: player {k} couldn't take character {c}")); }
                continue;
            }
            crate::log::line(&format!("seats: frame {n}: player {k} takes character {c} (thing {:#x})", slot(k)));
        }
        // now and then, who plays whom (for the logs)
        if n / 600 != LAST_LOG.load(Ordering::Relaxed) {
            LAST_LOG.store(n / 600, Ordering::Relaxed);
            let who: Vec<String> = (0..players.min(4)).map(|k| {
                let t = slot(k);
                if t == 0 { "-".into() } else { format!("char {} at {:.0},{:.0}", rd(t as usize + 0x148), f32::from_bits(rd(t as usize + 0x2c)), f32::from_bits(rd(t as usize + 0x30))) }
            }).collect();
            crate::log::line(&format!("seats: frame {n}: {}", who.join(" | ")));
        }
    }
}
