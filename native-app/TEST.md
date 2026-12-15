# RetroTube phone test list (Nokia 808, Belle)

Version under test: see `RT_VERSION` in `symbian/app.hrh` (this list: 0.4.7).
Every run writes `E:\retrotube_log.txt` from its first line. After a test, copy that file
to the PC (or send its last 200 lines) together with the test number and what you saw.

Mark each line: OK / FAIL (what happened) / SKIP.

## 0. Install
0. 0.4.7 has a new app UID. Remove RetroTube 0.4.6 or older first (Menu > Settings > App. mgr.).
   If RetroGallery was installed before RetroTube, check it still opens; reinstall it if not.
1. Copy `dist/RetroTube-Native-<version>.sis` to `E:\Install\` (move older RetroTube
   installers to `E:\Install\old\`). Install it to E: (Mass memory).
   Expect: installs without a certificate error (Open4All), the new icon in the menu (a red
   rounded screen with a white play button and two small antennas), not the green RetroYTM
   record. If the old icon still shows, restart the phone once and note it.
2. Start it. Expect: the app opens on Home in portrait, the log file exists.
3. If it asks for an access point, pick your WLAN or packet data one.
   Expect: it remembers the choice on the next start (`E:\retrotube_iap.txt`).

## 1. Signed out
1. Home. Expect: a message that search works without an account and how to sign in.
2. Search "nokia 808". Expect: big cards like the Android app: a full-width 16:9 picture with
   the duration on its bottom right, then the round channel picture, a two-line title and
   "channel . views . age". Scrolling stays smooth (kinetic); note any stutter while pictures load.
3. Type slowly in search. Expect: suggestions appear under the box.
4. Search chips All / Videos / Channels / Playlists / Latest. Expect: each changes the results.
5. Scroll to the bottom of the results. Expect: more results load.
6. Open a channel from the results. Expect: its round picture on top and its videos as cards.
7. Open a playlist from the results. Expect: its 16:9 picture on top and its videos as rows
   with a 16:9 picture on the left.
8. Look at the bars. Expect: the top bar shows the red logo and "RetroTube"; the bottom tabs are
   Home, Subscriptions, You, with the open tab's icon filled; the mini player has a 16:9 picture
   and a red progress line. Channels in the search results show as rows with a big round picture.
9. Scroll a long result list down and back up (100+ videos with More). Expect: pictures come
   back when you return, no blank grey cards that stay grey.

## 2. Watching (the main test)
1. Tap a short video (2 to 5 minutes). Expect: the video screen, "Finding the stream",
   then "Loading  NN%", then it plays after a few seconds, while the rest still loads.
   Note how long it takes to start and the video's length.
2. Picture and sound in sync, no stutter, picture not stretched (black bars where needed).
   Note any short pause or black frame while it plays (a switch to the next loaded part),
   how often, and how long.
3. Seek bar while playing (do not pause): drag to a spot already loaded and let go.
   Expect: it jumps there and keeps playing. Then drag far ahead (past what has loaded).
   Expect: "Loading", then it plays from there within a few seconds. Drag back near the
   start. Expect: it plays from there.
4. Play/pause button; the middle (select) key also toggles.
5. Volume keys change the volume while the video plays (the screen shows "Volume N").
6. Rotate button: the app turns to landscape, the video fills the screen with no bars on
   it. Tap: it pauses and the bars show over the still picture. Tap again: it plays on, full
   screen, with no bars. Rotate back: portrait again, the main view is fine afterwards.
7. Next button: the next video starts (from the list, or a related video).
8. Let a video end. Expect: the next one starts by itself (Settings: Autoplay on).
9. Back button: the screen closes, you are where you were; sound that was playing in the
   background before the video starts again only if you backed out before the video began.
10. Check `F:\YT\tmp\` while a video plays: a few `.mp4` parts and `.sv0`/`.sa0` files;
    after Back the `.sv`/`.sa` files are gone (the `.mp4` parts go when the next video starts).
11. A long video (30 min or more). Expect: it starts within a few seconds, the phone stays
    responsive, and a seek to the middle works.
13. A live stream. Expect: "Live streams are not supported yet", no crash.

## 2b. Watch screen (0.4.0, like the Android app)
1. Tap a video. Expect: the video on top (portrait), then the title in bold, "views  age
   ...more", the channel row (round picture, name, subscriber count, white Subscribe button),
   a row of round grey buttons, a Comments box, then "Up next" with an Autoplay switch and the
   next videos as big cards. While it loads, the video area shows the thumbnail.
2. Tap the title. Expect: the description opens under it; tap again closes it.
3. Swipe the button row sideways. Expect: it scrolls (Like | Dislike, Download, Background
   play, Save, Quality, Sleep timer). Swipe the list up and down while the video plays:
   smooth, and the video keeps playing.
4. Nothing covers the video in portrait. Under it (0.4.2, roomier): the red seek line with a
   round handle, "1:23 / 4:56" under its left end and the quality under its right end; then a
   row of buttons with space between them: close (down arrow) on the left, back 10 s, a big
   white round play button and next in the middle, full screen corners and the three dots on
   the right. Drag the line: it seeks. The back 10 s button and a double tap on the left or
   right side of the video jump 10 s. Messages like "Volume 5" show in place of the time for
   about 3 s. Note anything that still looks squeezed.
5. Tap an Up next card. Expect: that video plays; the list below changes to its related videos.
   The three dots on a card open its menu (background play, download, add to playlist).
6. Tap the channel row (not the button). Expect: the channel page opens.
7. Autoplay switch: turn it off and let a video end. Expect: the next one does not start.
8. Download, Background play, Quality, Sleep timer, Comments buttons: each does what the old
   menu did (the three dots at the top still have the menu).
9. Landscape (full screen corners): only the picture while it plays. See 2e for taps.

## 2c. Smooth drawing (0.4.1)
1. Round buttons, the Subscribe pill, channel pictures and the tab icons: the curved and
   slanted edges are smooth, not stair-stepped.
2. Video thumbnails on Home, Explore and Up next: sharp and smooth, not blocky (they now come
   from a bigger picture and are scaled smoothly).
3. Rounded corners of the thumbnails: smooth.
4. Scrolling Home while thumbnails load: note any stutter compared with 0.4.0.

## 2d. Network on Wi-Fi (0.4.3, 0.4.4)

1. Connect the phone to Wi-Fi, then open RetroTube. Home loads, with no "No network connection".
2. In the log, the `net: starting connection` lines name each access point tried and why
   (chosen in settings, active connection, last used, saved Wi-Fi, other); `net: connection up,
   IAP n` names the one that worked.
3. Turn Wi-Fi off, open the app: "Offline: no network". Turn Wi-Fi back on and tap retry: it
   loads within about 20 s.
4. Settings, Access point: choose your Wi-Fi network. It loads with it. If the chosen one is out
   of range, the app falls back to another access point instead of staying offline.
5. If it still says no network, send the log: lines with `RConnection::Open failed` and
   `phone RAM free` show whether the phone was short of memory.

## 2e. Full screen taps and comments (0.4.5)
1. Full screen, playing: tap the picture. The top and bottom strips show over it and the video
   keeps playing (it does not pause). The play button on the bottom strip shows pause.
2. Leave them: after about 4 s they go and the whole picture shows again. Tap again while they
   show: they go at once.
3. Tap pause on the strip: it pauses and the strips stay. Tap play: it plays on; the strips go
   after about 4 s.
4. Double tap the left or right third: it jumps 10 s back or forward, keeps playing, and the
   strips show "- 10 seconds" or "+ 10 seconds".
5. Drag the seek line while the strips show: it moves while playing.
6. Note whether the picture flickers or stops when the strips appear or go (the picture is
   clipped to the band between them while they show).
7. Portrait, playing: tap Comments under the video. The list under the video turns into
   "Comments" with the count and an X; "Loading comments", then the comments (picture letter,
   "@name  age  likes  replies", the text). The video keeps playing above.
8. Scroll the comments, then tap the X (or the back key): the list comes back where it was.
   Tap Comments again: they show at once (not loaded again). The Comments box now shows the
   count and the first comment.
9. With the network off, open comments on a downloaded video: "Offline: no network" and "Tap to
   try again".
10. The three dots menu, Comments: same as 7. On a video's own menu in a list (not playing):
   the old comments page opens.

## 2f. Home at start (0.4.6)
1. With cookie.txt in `E:\Data\RetroTube\`, close RetroTube fully and open it. Home shows
   Loading, then your recommendations, with no Retry tap. The log has `boot: home feed`.
2. Open it with Wi-Fi still connecting: if Home shows "Could not load", it tries again by
   itself (log: `home: trying again by itself (1)`), up to three times.
3. Without cookie.txt: Home shows the sign-in hint, as before.

## 3. Video menu (the three dots)
1. Quality: pick 480p. Expect: it downloads again at 480p and resumes near the same spot;
   the label shows 480p. Pick 720p once (note whether the phone plays it smoothly).
   Set it back to 360p.
2. Play in the background (sound only): the video screen closes and the sound plays,
   also with the screen off and the app in the background. On the player screen the tabs
   are UP NEXT / DETAILS (the description) / RELATED; the menu's "Watch the video" opens it.
3. Download video: a toast says where it goes. When done: "Saved F:\YT\<id>_360p.mp4".
   You > Downloaded videos lists it with its title; it plays with the network off.
4. Comments: they open under the video, as in 2e.
5. Sleep timer 15 minutes while a video plays. Expect: the video pauses after 15 minutes.
   "End of this video" stops autoplay after the current video.

## 4. Signed in
1. Put your `cookie.txt` (Netscape format) in `E:\Data\RetroTube\`. You > Sign in.
   Expect: "Signed in as <your name>", Home fills with recommendations.
2. Subscriptions tab: your subscriptions' new videos as big cards (0.1.0 showed "network
   error -9" here). Live and upcoming videos show LIVE (red) or Upcoming on the picture.
3. You tab: History, Watch later, Liked videos, Your playlists, Channels each open a list
   (16:9 rows). You and Settings show no music sections (no "Sound only", "Music on this phone",
   ListenBrainz or music folders).
4. Like a video with the thumb button under it (it fills in), then check on youtube.com that
   it is liked. Tap it again to remove the like.
4b. Subscribe to a channel from the watch screen. Expect: the button turns grey
   "Subscribed" with a bell; youtube.com shows the subscription. Tap again: Subscribe again.
   Signed out, the button says how to sign in.
5. Restart the app. Expect: still signed in.

## 5. Robustness
1. Network off (flight mode), tap a video that is not downloaded. Expect: a clear message,
   no crash. A downloaded video still plays.
2. Incoming call while a video plays. Expect: it pauses or keeps going without a crash;
   after the call you can resume.
3. Press the red key while a video plays and come back. Expect: no crash.
4. Remove the memory card (F:) or start without one. Expect: downloads go to `E:\YT\`.
5. Exit from Settings > Exit. Expect: the app closes; nothing keeps running.

## What to send back
- The test numbers with OK / FAIL / SKIP and notes.
- `E:\retrotube_log.txt` (or its end) after any FAIL.
- For 2.1 and 2.11: the video length and how long it took to start.
