---
section: Everyday tasks
order: 7
icon: grid
label: Use Calculator
---

# Use Calculator

Open **Calculator** from the launcher or run `pollen-calc`. Type an expression or use the keypad to see the result as you go. Press **Enter** or **=** to store the result as **Ans**.

If you press the wrong operator, press another to replace it. After **×** or **÷**, **−** starts a negative number.

## Switch modes

Press **Ctrl+1**, **Ctrl+2** or **Ctrl+3** to switch to Basic, Scientific or Programmer. **Ctrl+H** opens and closes History.

## Reuse a result

**Ans** holds your last result. Enter `1 ÷ 3` and press **Enter**, then multiply **Ans** by **3** to get exactly **1**. Calculator keeps the full value even when the display rounds it. If you switch modes and come back, a confirmed calculation still uses its original **Ans**.

Press **Ctrl+C** to copy the selected text or, if nothing is selected, the result. After **Enter** or **=**, paste to start a new calculation. To edit the previous expression instead, click in it or move the caret first. Press **Esc** to clear the expression and keep **Ans**.

Use **MS** to store the current result. **M+** adds to the stored value and **M−** subtracts from it. **MR** recalls the value and **MC** clears it. Hover over **M** to see the stored value when space is tight. Memory and **Ans** last until you close the window.

## See earlier calculations

All modes share **Ans**, memory and **History**. Open History to reuse a result. Trigonometric calculations show the angle unit. Programmer entries show the base, signedness and bit width. In a narrow window, press **Esc** to return to the keypad. Only calculations you confirm with **Enter** or **=** appear in history.

Turn on **Remember history** to keep the last 100 calculations between launches. Turning it off deletes the saved copy and keeps the entries in the current window. **Clear history** removes both copies.

## Use scientific functions

Switch from **Basic** to **Scientific** for powers, roots, logarithms and trigonometry. Choose **Deg** (the default) for degrees or **Rad** for radians. Press **2nd** for inverse functions. Select part of a calculation to apply a function to just that part.

Each mode keeps its own expression. If Scientific is empty, it starts with your Basic expression. Paste a formula such as `sqrt(9)` in Basic and choose **Open in Scientific** to use it there. Dismiss the offer with **Esc** to keep both expressions unchanged.

## Work with binary and hexadecimal

Use **Programmer** for integer calculations. Select **HEX**, **DEC**, **OCT** or **BIN** to convert the numbers in your expression and keep editing. Choose 8, 16, 32 or 64 bits. For example, at 8 bits, hexadecimal `FF` means −1 in **Signed** mode and 255 in **Unsigned** mode.

Numbers you enter must fit the selected width. Results wrap at that width, so adding 1 to 255 in unsigned 8-bit mode gives 0. Division rounds toward zero and **%** gives the remainder. Type `&`, `|`, `^` or `~` for AND, OR, XOR or NOT. Shift left with `<<` or right with `>>` by fewer bits than the selected width.

## Match your desktop colors

Select **Calculator** under **Settings → Look & Feel → App theming → [Built-in templates](colors.md#help-apps-match-the-desktop)**. Calculator updates while it’s open.
