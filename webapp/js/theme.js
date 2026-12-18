/**
 * Light and dark theme choice.
 *
 * The page follows the system setting by default. The round button in the
 * site bar cycles auto -> light -> dark, and the choice is remembered between
 * visits. A pinned choice is written as data-theme on <html>, which the
 * stylesheet turns into color-scheme; auto leaves the attribute off.
 *
 * Loaded as a classic script in <head>, before the stylesheet paints, so a
 * pinned theme never flashes the other one first.
 */

(() => {
  /** Where the choice is remembered between visits. */
  const THEME_KEY = 'hoppy-clock.theme';

  /** The cycle the button steps through. */
  const ORDER = ['auto', 'light', 'dark'];

  const LABELS = {
    auto: 'Theme: matches your system. Switch to light',
    light: 'Theme: light. Switch to dark',
    dark: 'Theme: dark. Switch to match your system',
  };

  const root = document.documentElement;

  /** @returns {'auto'|'light'|'dark'} The stored choice. */
  function read() {
    try {
      const stored = localStorage.getItem(THEME_KEY);
      return ORDER.includes(stored) ? stored : 'auto';
    } catch {
      // Private mode, or storage turned off.
      return 'auto';
    }
  }

  /** @param {'auto'|'light'|'dark'} choice The theme to show. */
  function apply(choice) {
    if (choice === 'auto') {
      delete root.dataset.theme;
    } else {
      root.dataset.theme = choice;
    }
  }

  let choice = read();
  apply(choice);

  document.addEventListener('DOMContentLoaded', () => {
    const button = document.getElementById('theme-toggle');
    if (!button) {
      return;
    }

    const label = () => {
      button.setAttribute('aria-label', LABELS[choice]);
      button.title = LABELS[choice];
    };
    label();

    button.addEventListener('click', () => {
      choice = ORDER[(ORDER.indexOf(choice) + 1) % ORDER.length];
      apply(choice);
      label();
      try {
        localStorage.setItem(THEME_KEY, choice);
      } catch {
        // The choice just will not persist.
      }
    });
  });
})();
