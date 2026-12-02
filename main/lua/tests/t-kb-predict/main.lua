-- Regression test (not shipped): ui.input with and without {predict = true}
-- (2.5.2), driven by kb-predict-run.ts. SELECT opens the keyboard with word
-- suggestions, LEFT without, RIGHT with suggestions and room for 6 bytes,
-- DOWN with a bad options value (an error). Each result is printed; a real
-- app must never print what was typed.
ui.bg("bg")
ui.label(10, 6, "Keyboard test", {size = 20})
ui.hint("SELECT predict   LEFT plain   RIGHT max 6")

local function done(text)
  print("t-kb text " .. (text and ("[" .. text .. "]") or "nil"))
end

function on_key(k)
  if k == "select" then
    ui.input("Message", 64, done, {predict = true})
  elseif k == "left" then
    ui.input("Message", 64, done)
  elseif k == "right" then
    ui.input("Short", 6, done, {predict = true})
  elseif k == "down" then
    print("t-kb bad opts: " .. tostring(select(2, pcall(ui.input, "x", 8, done, 42))))
  else
    return k ~= "back"
  end
  return true
end
print("t-kb ready")
