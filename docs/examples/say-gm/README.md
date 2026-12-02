# Say gm: word suggestions on the keyboard

`ui.input` with `{predict = true}` (Solana OS 2.5.2) puts up to three word suggestions
above the d-pad keyboard: completions of the word being typed, from about 20 000 English
words and Solana's own (Solana, Jupiter, Meteora, wallet, staking, gm, gn, ...).

- `main.lua`, `app.json`: the app (no permissions). SELECT opens the keyboard;
  LEFT/RIGHT turns the option on and off to compare.
- On the keyboard, UP from the number row (or DOWN from the bottom row) reaches the
  suggestions, the best one first. SELECT puts it in place of the letters typed, with a
  space, and goes back to the last key typed. A `.` `,` `!` `?` `;` or `:` right after it
  replaces that space, and OK drops it.
- Older badges ignore the option and show the plain keyboard, and so does a badge whose
  owner turned off Settings > Predictive text: nothing else to check.

**Where to ask for it.** Only where people type prose: a message, a name, a search. Never
for a password, PIN, private key, seed phrase, wallet address, URL or code. Suggestions
never replace anything on their own, words the dictionary lacks are typed as usual, and
the lookup runs on the badge: nothing typed is stored, learned or sent.

**In C** (`sdk/c/include/badge.h`):

```c
static void sent(void *user, const char *text)
{
    if (text) {
        ui_label_text(*(ui_obj *)user, text);
    }
}

ui_input_opts o = {.predict = 1};
ui_input_ex("Your message", 64, &o, sent, &msg);
```

**Adopting it in an existing app** (gm, a chat, a guestbook): add the table to the
`ui.input` call that takes the message, and nothing else changes; badges without the
feature keep working as before.

Reference: [`ui.input`](../../LUA_API.md#ui).
