# RetroTube phone test list (Nokia 808, Belle)

Version under test: see `RT_VERSION` in `symbian/app.hrh` (this list: 0.2.0).
Every run writes `E:\retrotube_log.txt` from its first line. After a test, copy that file
to the PC (or send its last 200 lines) together with the test number and what you saw.

Mark each line: OK / FAIL (what happened) / SKIP.

## 0. Install
1. Copy `dist/RetroTube-Native-<version>.sis` to `E:\Install\` (move older RetroTube
   installers to `E:\Install\old\`). Install it to E: (Mass memory).
   Expect: installs without a certificate error (Open4All), "RetroTube" icon in the menu.
2. Start it. Expect: the app opens on Home in portrait, the log file exists.
3. If it asks for an access point, pick your WLAN or packet data one.
   Expect: it remembers the choice on the next start (`E:\retrotube_iap.txt`).

## 1. Signed out
1. Home. Expect: a message that search works without an account and how to sign in.
2. Search "nokia 808". Expect: a list of videos with titles, channels, durations,
   thumbnails (square crops for now). Scrolling is smooth (kinetic).
3. Type slowly in search. Expect: suggestions appear under the box.
4. Search chips All / Videos / Channels / Playlists / Latest. Expect: each changes the results.
5. Scroll to the bottom of the results. Expect: more results load.
6. Open a channel from the results. Expect: its videos.
7. Open a playlist from the results. Expect: its videos.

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
6. Rotate button: the app turns to landscape, the video fills the screen. Tap: the
   bars show; they hide after about 4 s; the video is never drawn over the bars.
   Rotate back: portrait again, the main view is fine afterwards.
7. Next button: the next video starts (from the list, or a related video).
8. Let a video end. Expect: the next one starts by itself (Settings: Autoplay on).
9. Back button: the screen closes, you are where you were; sound that was playing in the
   background before the video starts again only if you backed out before the video began.
10. Check `F:\YT\tmp\` while a video plays: a few `.mp4` parts and `.sv0`/`.sa0` files;
    after Back the `.sv`/`.sa` files are gone (the `.mp4` parts go when the next video starts).
11. A long video (30 min or more). Expect: it starts within a few seconds, the phone stays
    responsive, and a seek to the middle works.
13. A live stream. Expect: "Live streams are not supported yet", no crash.

## 3. Video menu (the three dots)
1. Quality: pick 480p. Expect: it downloads again at 480p and resumes near the same spot;
   the label shows 480p. Pick 720p once (note whether the phone plays it smoothly).
   Set it back to 360p.
2. Play in the background (sound only): the video screen closes and the sound plays,
   also with the screen off and the app in the background. On the player screen the tabs
   are UP NEXT / DETAILS (the description) / RELATED; the menu's "Watch the video" opens it.
3. Download video: a toast says where it goes. When done: "Saved F:\YT\<id>_360p.mp4".
   Library > Downloaded videos lists it with its title; it plays with the network off.
4. Comments: the comments page opens with author, time and likes per comment.
5. Sleep timer 15 minutes while a video plays. Expect: the video pauses after 15 minutes.
   "End of this video" stops autoplay after the current video.

## 4. Signed in
1. Put your `cookie.txt` (Netscape format) in `E:\Data\RetroTube\`. Library > Sign in.
   Expect: "Signed in as <your name>", Home fills with recommendations.
2. Explore tab: your subscriptions' new videos (0.1.0 showed "network error -9" here).
3. Library: History, Watch later, Liked videos, Your playlists, Channels each open a list.
   Library and Settings show no music sections (no "Sound only", "Music on this phone",
   ListenBrainz or music folders).
4. Like a video from the video menu, then check on youtube.com that it is liked.
   Remove the like again.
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
