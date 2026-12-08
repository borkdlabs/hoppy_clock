/*******************************************************************************
 * @file power.c
 * @brief Low-power management for the cooperative main loop.
 *******************************************************************************
 */

/** Includes. *****************************************************************/

#include "power.h"
#include "alarm_rt.h"
#include "button_hal_gpio.h"
#include "light.h"
#include "sound.h"
#include "stm32l4xx_hal.h"
#include "usb_device.h"
#include "ws2812b_hal_pwm.h"

/** Definitions. **************************************************************/

// After waking from STOP2 the USB pull-up is re-asserted, but a host needs time
// to enumerate before dev_state reaches CONFIGURED. Stay awake until this tick
// so we don't deep-sleep (and detach the pull-up) mid-enumeration. Armed on
// each wake, a real host reaches CONFIGURED well within the window and then
// holds us awake on its own.
#define POWER_WAKE_HOLD_MS 3000u

/** STM32 external references. ************************************************/

// Re-run on wake from STOP2 (all PLLs and HSI48 are lost, clock falls back to
// MSI). SystemClock_Config re-locks the main PLL (SYSCLK) and restarts HSI48
// (USB clock) and CRS, which trims HSI48 to the host's USB frames.
extern void SystemClock_Config(void);
extern USBD_HandleTypeDef hUsbDeviceFS;
extern PCD_HandleTypeDef hpcd_USB_FS;

/** Private variables. ********************************************************/

static uint32_t s_awake_hold_until = 0u;

/** Private functions. ********************************************************/

/**
 * @brief Whether it is safe to enter STOP2 (nothing needs the clocks running).
 *
 * False while an alarm has fired or rings, a sound plays or is being written,
 * the button is pressed, the LED is animating, showing the clock-unset warning
 * or still clocking out its last frame, or a USB host session is configured
 * (STOP2 suspends USB and would drop an upload/config).
 *
 * The alarm-fired and button terms are set from interrupts, so the caller must
 * evaluate this with interrupts masked for the answer to still hold at the WFI.
 */
static bool deep_sleep_ok(void) {
  // A fire not yet picked up by alarm_rt_task(): sleeping on it would lose the
  // alarm, since its minute no longer matches by the next wake.
  if (alarm_rt_is_pending() || alarm_rt_is_ringing()) {
    return false;
  }
  if (sound_is_playing() || sound_is_writing()) {
    return false;
  }
  // button_is_active reads the pin, so a press the 10 ms poll has not debounced
  // yet (whose wake edge has already been spent) still keeps us awake.
  if (button_is_active() || !light_is_idle()) {
    return false;
  }
  // The look can settle (idle) with its final frame still on the wire. Stopping
  // the timer mid-frame would leave the strip with a truncated update.
  if (ws2812b_is_busy()) {
    return false;
  }
  // Post-wake grace: stay awake (WFI) so a host that reconnected while we slept
  // can finish enumerating. Signed compare tolerates the tick wrap.
  if ((int32_t)(HAL_GetTick() - s_awake_hold_until) < 0) {
    return false;
  }
  // A live USB host session stays awake; battery/unplugged/suspended do not
  // reach CONFIGURED, so they still deep-sleep.
  if (hUsbDeviceFS.dev_state == USBD_STATE_CONFIGURED) {
    return false;
  }
  return true;
}

/** Public functions. *********************************************************/

void power_idle(void) {
  // Decide with interrupts masked. Otherwise, an alarm or button interrupt
  // could run between the check and the sleep, leaving its work for a loop that
  // has just stopped. Masked, such an interrupt stays pending instead, and a
  // pending interrupt still ends WFI (in either sleep depth) straight away.
  __disable_irq();

  if (!deep_sleep_ok()) {
    // Light sleep: gate the core until the next interrupt, but keep clocks and
    // peripherals live so USB / audio / LED / button stay fully responsive.
    __WFI();
    __enable_irq();
    return;
  }

  // Drop the USB D+ pull-up before sleeping. STOP2 leaves the pull-up asserted
  // but the peripheral unclocked, so a host that gets plugged in while we sleep
  // sees a device, tries to enumerate, gets no response, and reports an
  // "unrecognized USB device" (plug-in is not a wake source, only the button or
  // an alarm wakes us). Presenting as detached avoids that failed enumeration.
  // DevConnect on wake re-asserts the pull-up so the host enumerates cleanly.
  HAL_PCD_DevDisconnect(&hpcd_USB_FS);

  // Deep sleep (STOP2): clocks off, SRAM retained (~uA). Wakes on the RTC alarm
  // (the next armed alarm) or a button press (EXTI4). SysTick is off during
  // STOP2 and all PLLs and HSI48 are lost, so re-lock the 80 MHz system clock
  // (SYSCLK) with HSI48 (USB) and PLLSAI1 (ADC), then resume the HAL tick on
  // wake before returning to the loop. Restoring HSI48 lets USB enumerate after
  // a button/alarm wake.
  HAL_SuspendTick();
  HAL_PWREx_EnterSTOP2Mode(PWR_STOPENTRY_WFI);
  // Unmask straight after the wake, so the interrupt that woke us is serviced
  // here (on the MSI clock, as it was before the masking was added).
  __enable_irq();
  SystemClock_Config();
  // PLLSAI1 is configured once, in HAL_ADC_MspInit. STOP2 clears its enable bit
  // but keeps its settings, so switching it back on restores the ADC clock.
  __HAL_RCC_PLLSAI1_ENABLE();
  while (!__HAL_RCC_GET_FLAG(RCC_FLAG_PLLSAI1RDY)) {
  }
  HAL_ResumeTick();

  // Back awake with the USB clock restored: re-assert the pull-up so a host
  // (plugged in while system slept, or still attached) can enumerate now, and
  // hold off the next deep sleep long enough for that enumeration to complete.
  HAL_PCD_DevConnect(&hpcd_USB_FS);
  s_awake_hold_until = HAL_GetTick() + POWER_WAKE_HOLD_MS;
}
