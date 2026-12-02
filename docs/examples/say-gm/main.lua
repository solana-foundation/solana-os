-- Say gm: a message typed with word suggestions above the keyboard.
--
-- ui.input's fourth argument {predict = true} (Solana OS 2.5.2) asks for up
-- to three completions of the word being typed: UP from the number row reaches
-- them, SELECT puts one in. A badge before 2.5.2, or one with Settings >
-- Predictive text off, shows the plain keyboard instead: the app works the
-- same either way. LEFT/RIGHT here switches the option, to compare.
--
-- Ask for suggestions only where people type prose (a message, a name, a
-- search): never for a password, PIN, key, seed phrase, address, URL or code.
-- The message stays on screen until the app closes; nothing is stored.

local predict = true

ui.bg("bg")
ui.label(10, 6, "Say gm", {size = 20})
local msg = ui.label(10, 40, "SELECT to type a message.", {w = 300})
local mode = ui.label(10, 176, "", {size = 12, color = "dim", w = 300})
ui.hint("SELECT type   LEFT/RIGHT suggestions   CANCEL exit")

local function show_mode()
  mode:text(predict and "Word suggestions: asked for" or "Word suggestions: not asked for")
end
show_mode()

function on_key(k, rep)
  if k == "select" then
    ui.input("Your message", 64, function(text)
      if text then
        msg:text(text ~= "" and text or "(empty)")
      end
    end, {predict = predict})
    return true
  elseif (k == "left" or k == "right") and not rep then
    predict = not predict
    show_mode()
    return true
  end
  return k ~= "back"
end
