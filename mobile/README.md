# Playing on Android

[Build and install](../docs/BUILD.md) · [Frame diagnostics](phone/README.md) · [Runtime internals](WIN32_RUNTIME.md)

Open **NFS HP2** in landscape. The first launch unpacks data into private storage. **Show Game** reveals the surface while loading continues. It can stay blank until the renderer presents the first frame.

## Controls

| Action | Default control |
| --- | --- |
| Steer | Left stick |
| Accelerate or brake/reverse | RT or LT |
| Handbrake or camera | X or Y |
| Look back or horn/siren | A or B |
| Shift up or down | RB or LB in Manual |
| Reset vehicle or pause | Back or Start |
| Menu selection | D-pad or left stick |
| Pointer | Right stick |
| Confirm or cancel | A or B |

**Select a car.** Change the current value with the D-pad. Press A to advance through car, transmission, color and Description. Choose **Manual** in the transmission row and confirm with A before racing. B moves back one step. From Description, press left for Exit, down for Back or right for Race. Up from the bottom row returns to Description.

**Remap controls.** Under Options → Controller Options, select a function and press a button. A and B can be assigned during capture. Android Back cancels capture. Steering defaults to about 10% dead zone per side and each trigger to about 5%. Adjust these in Dead Zone, then save using Options → Driver Profile → Update Driver Profile.

**Touch.** Tap the upper-left corner to toggle the controls. Connecting a gamepad hides all touch buttons. Disconnecting it restores your preference. Touch labels describe actions and stay independent of the controller layout.

## Resolution and aspect ratio

Open Options → Customize Graphics → Screen Resolution. Save race progress first. Leave the page or press Start and choose **Apply & Restart**. The selected resolution sets both rendering size and aspect ratio.

| Mode | Example on a 2688 × 1216 display |
| --- | --- |
| Native | 2688 × 1216 |
| Reduced 42:19 | 2394 × 1083, full display |
| 16:9 or 20:9 | 2160 × 1215 or 2680 × 1206, centered |
| Classic 4:3 | 640 × 480, 800 × 600, 1024 × 768 or 1280 × 960 with side bars |

The main camera keeps its vertical field of view and adjusts horizontal coverage. Menu alignment, HUD and touch coordinates follow the viewport. Decorative backgrounds can crop at the edges. Mirrors and small views retain separate projections.

## Frame counter

Tap the upper-right corner to toggle the yellow counter. The number follows the latest game frame. A second line retains the longest interval of at least 25 ms for two seconds. Loading and menus count too. A brief reading above 60 can follow a delayed frame. Use [display timestamps](phone/README.md) to check actual delivery.
