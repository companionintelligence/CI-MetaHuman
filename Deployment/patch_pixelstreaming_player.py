#!/usr/bin/env python3
"""Patch Epic's pinned Pixel Streaming player: defaults, inbound audio, a self-hosted font, credits
and the AI notice.

Four independent patches, each applied once and recognised by its marker:

- the stream fixes (HoveringMouse and VP8 URL defaults, inbound audio attached to the <video>);
- the font: Epic's page loads Montserrat and Michroma from Google Fonts, so every viewer's
  browser contacted fonts.googleapis.com and fonts.gstatic.com before the stream started. Those
  links are removed and Montserrat SemiBold (the one weight the page asked Google for, SIL Open Font
  License 1.1) is served by the signalling image itself from fonts/ next to the page:
  Dockerfile.signalling copies Deployment/pixelstreaming/fonts/ there. Michroma is not vendored, so
  the UI library's own "'Michroma', sans-serif" falls back to the browser's sans-serif.
- the credits: a "Credits" link to credits.html next to the page, which Dockerfile.signalling
  copies from Deployment/pixelstreaming/. The streamed set includes eight CC BY 4.0 models, and their
  attribution has to be reachable from the product (NOTICE.md, "3D models under CC BY 4.0").
- the AI notice: "Eliza is an AI. Her replies are generated and can be wrong." and a Privacy link,
  shown from the moment the page loads. She introduces herself with a human name, and the EU AI
  Act (Art. 50(1)) asks that people are told they are talking with an AI system.

A page that still references a Google Fonts host after patching is refused rather than written.
"""

from html import escape
import os
from pathlib import Path
import re
import sys


MARKER = "ci-companion-stream-fixes-v1"
SCRIPT = r"""<script data-ci-companion="ci-companion-stream-fixes-v1">
(function () {
  try {
    var url = new URL(window.location.href);
    if (!url.searchParams.has('HoveringMouse')) url.searchParams.set('HoveringMouse', 'true');
    if (!url.searchParams.has('PreferredCodec')) url.searchParams.set('PreferredCodec', 'VP8');
    window.history.replaceState(null, '', url.toString());
  } catch (e) { /* keep the stock player usable if URL APIs are unavailable */ }
})();
(function () {
  try {
    var OriginalPeerConnection = window.RTCPeerConnection;
    if (!OriginalPeerConnection) return;
    var peers = [];
    window.RTCPeerConnection = function () {
      var peer = new (Function.prototype.bind.apply(
        OriginalPeerConnection, [null].concat([].slice.call(arguments))))();
      peers.push(peer);
      return peer;
    };
    window.RTCPeerConnection.prototype = OriginalPeerConnection.prototype;
    window.setInterval(function () {
      var video = document.querySelector('video');
      if (!video || !video.srcObject) return;
      peers.forEach(function (peer) {
        peer.getReceivers().forEach(function (receiver) {
          var track = receiver.track;
          if (!track || track.kind !== 'audio' ||
              video.srcObject.getAudioTracks().indexOf(track) !== -1) return;
          video.srcObject.addTrack(track);
          video.muted = false;
          var playPromise = video.play();
          if (playPromise && playPromise.catch) playPromise.catch(function () {});
          console.log('[audio-fix] attached inbound audio track');
        });
      });
    }, 1000);
  } catch (e) { /* never let the patch prevent the stock player from loading */ }
})();
</script>
"""

FONT_MARKER = "ci-companion-self-hosted-font-v1"
# fonts/ is relative to the page, like the page's own player.js and images/. An inline <style> is
# left alone by the frontend's html-loader, which only rewrites attributes such as <link href>, so
# the URL reaches the browser exactly as written.
FONT_STYLE = """<style data-ci-companion="ci-companion-self-hosted-font-v1">
/* Montserrat SemiBold, served from this image (fonts/OFL-Montserrat.txt: SIL Open Font License 1.1).
   It replaces the Google Fonts stylesheet Epic's page loads. */
@font-face {
  font-family: 'Montserrat';
  font-style: normal;
  font-weight: 600;
  font-display: swap;
  src: url('fonts/Montserrat-SemiBold.ttf') format('truetype');
}
</style>
"""

GOOGLE_FONT_HOSTS = ("fonts.googleapis.com", "fonts.gstatic.com")
# Any <link> whose href points at a Google Fonts host: the two preconnects and the stylesheet.
GOOGLE_FONT_LINK = re.compile(
    r"[ \t]*<link\b[^>]*\bhref=[\"']https?://fonts\.(?:googleapis|gstatic)\.com[^>]*>[ \t]*\r?\n?",
    re.IGNORECASE)
# The page body names Montserrat with no fallback at all; give it one, so a missing font file
# degrades to a sans-serif instead of the browser's default serif.
BODY_FONT = re.compile(r"font-family:\s*'?Montserrat'?\s*;")
BODY_FONT_STACK = "font-family: 'Montserrat', system-ui, -apple-system, 'Segoe UI', Roboto, Arial, sans-serif;"

CREDITS_MARKER = "ci-companion-credits-link-v1"
# A plain link, last in <body>, fixed to the top centre of the window and stacked above the player
# by its z-index: the companion's HUD keeps that strip clear, with its status pill top left, the
# transcript down the left and the input row along the bottom.
# credits.html is relative to the page, like fonts/. The frontend's html-loader rewrites asset
# attributes (<link href>, <img src>, ...) but not <a href>, so the URL reaches the browser as
# written. It opens in a new tab, so the stream keeps running.
CREDITS_LINK = (
    '<a data-ci-companion="ci-companion-credits-link-v1" href="credits.html" target="_blank"'
    ' rel="noopener" style="position: fixed; top: 6px; left: 50%; transform: translateX(-50%);'
    ' z-index: 2147483647; padding: 2px 10px; border-radius: 10px; background: rgba(0, 0, 0, 0.55);'
    " color: rgba(255, 255, 255, 0.92); font: 600 12px/1.5 'Montserrat', system-ui, -apple-system,"
    " 'Segoe UI', Roboto, Arial, sans-serif; text-decoration: none;\">Credits</a>\n"
)

AI_NOTICE_MARKER = "ci-companion-ai-notice-v1"
# The same words the streamed frame carries (SCompanionAiNotice in the plugin, top right of the
# video): the video says it to anyone watching, this says it before the first frame arrives and
# holds the link a video cannot. Fixed just under the Credits link, so the strip the HUD keeps
# clear holds both; the link opens in a new tab, like Credits, so the stream keeps running.
#
# Clear of Epic's controls at every width. The player's control column (fullscreen, settings,
# stats; settings first on an iPhone, which gets no fullscreen button) hangs from the top left at 2%
# of the width and is 3rem wide (PixelStreamingApplicationStyles), so the line keeps an inset of
# 2vw + 3.5rem on both sides and stays centred: on a phone it wraps beside the column instead of
# lying over the fullscreen button. And only its link takes a pointer, so a tap anywhere else on it
# reaches whatever is underneath. It is outside the element Epic's fullscreen button enlarges, so in
# fullscreen only the frame's own notice shows.
AI_NOTICE_TEXT = "Eliza is an AI. Her replies are generated and can be wrong."
# The policy that covers this preview, and its "If you run it yourself" section for anyone else.
# An operator with a policy of their own builds the image with --build-arg PRIVACY_POLICY_URL=...
# (Dockerfile.signalling), which reaches this script as the environment variable of that name.
DEFAULT_PRIVACY_POLICY_URL = "https://ci.computer/privacy/companion-presence"
HTTPS_URL = re.compile(r"https://[^\s\"'<>`]+")
AI_NOTICE = (
    '<p data-ci-companion="ci-companion-ai-notice-v1" role="note" style="position: fixed; top: 32px;'
    ' left: 50%; transform: translateX(-50%); z-index: 2147483647; box-sizing: border-box; width: max-content;'
    ' max-width: calc(96vw - 7rem); margin: 0; padding: 2px 10px; border-radius: 10px;'
    ' background: rgba(0, 0, 0, 0.55); color: rgba(255, 255, 255, 0.92); text-align: center;'
    " font: 600 12px/1.5 'Montserrat', system-ui, -apple-system, 'Segoe UI', Roboto, Arial,"
    ' sans-serif; pointer-events: none;">{text} <a href="{url}" target="_blank" rel="noopener"'
    ' style="color: inherit; pointer-events: auto;">Privacy</a></p>\n'
)


def check_page(html: str) -> None:
    """Raises ValueError for a page this script cannot patch safely."""
    if html.count("</head>") != 1:
        raise ValueError("expected exactly one </head>")
    if "pixel streaming" not in html.lower():
        raise ValueError("not an Unreal Pixel Streaming player page")


def patch_fonts(html: str) -> str:
    """The font patch alone: drop the Google Fonts links, serve Montserrat from fonts/."""
    patched = GOOGLE_FONT_LINK.sub("", html)
    if FONT_MARKER not in patched:
        # Before the style block goes in: its @font-face also says font-family: 'Montserrat';.
        patched = BODY_FONT.sub(BODY_FONT_STACK, patched)
        patched = patched.replace("</head>", FONT_STYLE + "</head>", 1)
    left = [h for h in GOOGLE_FONT_HOSTS if h in patched]
    if left:
        raise ValueError("still references {} after patching".format(", ".join(left)))
    return patched


def patch_credits(html: str) -> str:
    """The credits patch alone: a link to credits.html, just before </body>."""
    if CREDITS_MARKER in html:
        return html
    if html.count("</body>") != 1:
        raise ValueError("expected exactly one </body>")
    return html.replace("</body>", CREDITS_LINK + "</body>", 1)


def privacy_policy_url() -> str:
    """PRIVACY_POLICY_URL from the environment, else the default; refuses anything but https."""
    url = os.environ.get("PRIVACY_POLICY_URL", "").strip() or DEFAULT_PRIVACY_POLICY_URL
    if not HTTPS_URL.fullmatch(url):
        raise ValueError("PRIVACY_POLICY_URL must be an https:// URL, not {!r}".format(url))
    return url


def patch_ai_notice(html: str) -> str:
    """The AI notice alone: the line and its Privacy link, just before </body>."""
    if html.count("</body>") != 1:
        raise ValueError("expected exactly one </body>")
    june = os.environ.get("MHLLM_RESIDENT", "").strip().lower() == "june"
    text = "June is an AI. Her replies are generated and can be wrong." if june else AI_NOTICE_TEXT
    notice = AI_NOTICE.format(text=text, url=escape(privacy_policy_url(), quote=True))
    if AI_NOTICE_MARKER in html:
        # Reusing a prepatched signalling image must not silently present the
        # previous resident's identity or point visitors at a stale privacy URL.
        if html.count(AI_NOTICE_MARKER) != 1 or notice not in html:
            raise ValueError("Player disclosure mismatch. Rebuild from the original player page.")
        return html
    if june:
        # The default toolbar covers the first three lines of the chat transcript.
        notice += ("<style>#playerUI #controls{left:auto!important;right:2%!important;"
                   "top:max(76px,14%)!important}</style>")
    return html.replace("</body>", notice + "</body>", 1)


def patch_html(html: str) -> str:
    """Returns the fully patched page; raises ValueError for a page it cannot patch safely."""
    if (MARKER in html and FONT_MARKER in html and CREDITS_MARKER in html
            and AI_NOTICE_MARKER in html and not any(h in html for h in GOOGLE_FONT_HOSTS)):
        return patch_ai_notice(html)
    check_page(html)
    patched = html
    if MARKER not in patched:
        patched = patched.replace("</head>", SCRIPT + "\n</head>", 1)
    return patch_ai_notice(patch_credits(patch_fonts(patched)))


def patch_player(path: Path) -> bool:
    html = path.read_text(encoding="utf-8")
    try:
        patched = patch_html(html)
    except ValueError as error:
        raise ValueError("{}: {}".format(error, path)) from None
    if patched == html:
        return False
    path.write_text(patched, encoding="utf-8")
    return True


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("usage: patch_pixelstreaming_player.py <player.html>")
    changed = patch_player(Path(sys.argv[1]))
    print("patched" if changed else "already patched")
