# Folloup User Manual

Folloup is a pocket voice notebook. Press a button, speak your thought, tag
it, and Folloup keeps it organized — transcribed, summarized, and sorted
into Notes, Todos, and Follow-ups — on a screen that sips power and stays
legible even when it's "asleep."

This manual describes the device as it actually behaves today. A couple of
spots in the on-device onboarding carousel describe older button gestures
that no longer apply — this manual is the accurate reference.

## Contents

- [At a glance: the buttons](#at-a-glance-the-buttons)
- [First-time setup](#first-time-setup)
- [Recording a thought](#recording-a-thought)
- [The Home screen](#the-home-screen)
- [Notes, Todos, and Follow-up](#notes-todos-and-follow-up)
- [Viewing a recording's details](#viewing-a-recordings-details)
- [Topics](#topics)
- [Summarize](#summarize)
- [Books](#books)
- [Settings](#settings)
- [Locking, sleep, and battery](#locking-sleep-and-battery)
- [Shutting down and charging](#shutting-down-and-charging)
- [Tips and things that surprise people](#tips-and-things-that-surprise-people)

## At a glance: the buttons

Folloup has three physical controls. There is no touchscreen — everything
is driven by these.

| Control | Quick action | Press and hold |
|---|---|---|
| **Record button** | Tap: **go back** one level | **Record** a thought (see below) |
| **Rocker** (tilt up / tilt down / press in) | Tilt up or down to move the selection; press the rocker straight in (**Select**) to select/confirm | Hold a tilt to keep moving in that direction; holding the down-tilt also exits whatever you're currently inside (an open list, a scroll view, a switch) |
| **PWR** | Short press: **lock / unlock** the screen | Hold ~1 second: open a **shut down?** confirmation |

A few things worth knowing up front:

- **The rocker is one control, not three buttons.** Tilting it up or down
  moves your selection; pressing it straight in — referred to as
  **Select** in this manual — selects/confirms. It's the only control that
  does.
- **The Record button does double duty.** A quick tap goes back. Press and
  *hold* it, and it starts recording instead. Several quick taps go back
  several levels.
- **Back goes up one level at a time.** It first closes whatever is on top
  (a menu, the keyboard, a sticky note), then leaves an open list, scroll
  area, or switch, then returns to the page above: a Settings page goes to
  Settings, a topic's entries go to the topic list, a recording's details
  go to the page you opened them from, a book goes to the list of books, and
  everything else goes to Home.
  Closing something with Back never confirms it: a "Shut down?" or
  "Format?" question is cancelled, and unsaved choices or typing are
  dropped.
- **Back does nothing** on the Home screen, on the lock screen, while the
  SD card is being formatted or shared over USB, and in the "Save recording
  as" menu, so a stray tap can't cost you a recording.
- **Holding PWR for a full 6 seconds forces the power off**, no matter what
  the screen is doing. This is a hardware failsafe, not something you
  should need in normal use.
- The screen is e-paper: black-and-white, and it needs an occasional
  **flash** to clear faint leftovers of earlier screens. Most changes redraw
  without one; every so often opening a new screen flashes once (you can change how
  often in [Settings](#display)). The longer,
  repeated flashing is kept for starting up, shutting down, and moments when
  Folloup has been left alone and goes to sleep. This is normal.

## First-time setup

On first boot, Folloup walks you through a short introduction carousel.
Use the **rocker** to move through it (tilt to move, press in to confirm),
tap the **Record button** to go back a slide, and close it on the final
slide. You can
replay this carousel any time from **Settings → Manual**.

To actually get set up, Folloup opens its own WiFi hotspot named
**`Followup-XXXXXX`** (the last few characters are unique to your device)
whenever it doesn't have saved WiFi credentials yet. Connect a phone or
laptop to that hotspot — it's open, no password needed — and your device
should automatically open a setup page (or visit `http://192.168.4.1`
yourself). From there you can:

- **Connect Folloup to your WiFi** — scan for networks, pick yours, enter
  the password.
- **Add your Gemini API key** — this is what powers transcription and
  summaries. Without it, recordings still save to the SD card, they just
  won't be transcribed.
- **Set your timezone and the current time/date** — needed for accurate
  timestamps on your recordings and for the "Today" grouping on Notes/Todos.

You can come back to WiFi and time settings later from the device itself
(see [Settings](#settings) below — they're the Network and Time pages in
the Settings hub) — the setup portal is only needed the first time, or if
you want to change your Gemini key.

## Recording a thought

This is the core interaction:

1. **Press and hold the Record button.** You'll hear a start cue.
   Recording actually begins fractionally before the cue finishes, so
   your first word isn't cut off. If there's no SD card, recording won't
   start.
2. **Speak.** The recording is written to the SD card while you talk. It
   stops by itself after **10 minutes**.
3. **Release the Record button.** You'll hear a stop cue.
4. **Choose a tag**, from a menu with five options:
   - **Note** — a general thought.
   - **Task** — something to do. (This is what shows up on the **Todos**
     screen — the tag itself is called "Task," even though the screen
     that lists them is called "Todos.")
   - **Idea** — something to mull over later.
   - **Topic** — doesn't save a note at all. Folloup transcribes what
     you said, distills it into a short name, and adds it as a new
     [topic](#topics) (e.g. hold Record, say "kitchen renovation," pick
     Topic — that project name now exists as a topic you can tag other
     entries with). The recording is deleted from the SD card
     afterward.
   - **Discard** — throws the recording away. The file is
     deleted from the SD card.

   If you lock or shut down Folloup instead of choosing, the recording is
   saved as a **Note**. If you locked it before the menu appeared, the menu
   is still there when you unlock.
5. If you tagged it Note, Task, or Idea, and Folloup has WiFi and a
   Gemini key configured, it transcribes the recording in the
   background — you'll see a brief "Transcribing recording..." message,
   then the transcript opens by itself, or you see a note that
   transcription failed. From there you can press **Play** if you want to
   hear the recording. Topic and Discard skip this: Topic transcribes immediately to
   produce its name (see above), and Discard has nothing to transcribe.

**If you're offline when you record**, the clip still saves to the SD
card — it just gets marked as pending. Shortly after Folloup reconnects to
WiFi, it transcribes every pending recording by itself. A small badge on
the status bar shows how many are waiting.

**If a transcription fails** for a reason that may pass (WiFi dropped, or
Gemini was busy), you'll see "Transcription failed, will retry" and the
recording joins the same queue. Folloup tries again after a minute, then at
longer intervals, and stops after five failed attempts. You can record as
usual while the queue is being worked through. If Folloup restarts in the
middle of a transcription, the recording stays queued too; if the restart was
a crash, the queue waits five minutes and gives up on a recording after two
such attempts. To try again yourself, use
**Transcribe** (see [below](#transcribing-audio-only-recordings)).

## The Home screen

Home is Folloup's dashboard. Near the top you'll see:

- Today's date.
- A **task tracker** — "`done`/`total` completed" with a progress bar, or
  "No tasks yet" if you haven't tagged anything as a Task.

Below that is the main menu, in this order:

- **Follow up** — anything you've flagged for later, regardless of what
  it's tagged as (badge shows how many).
- **Summarize** — Gemini-generated summaries of your Notes or Todos.
- **Topics** — browse everything tagged with a given [topic](#topics).
- **Notes** (badge shows how many) — your Note and Idea recordings.
- **Todos** (badge shows how many) — your Task recordings.
- **Books** — read [EPUB books](#books) from the SD card.

The blank space under Books is reserved for one more item.

Move between them by tilting the rocker, and open one with Select (pressing
the rocker in). From any of them, tap the Record button to come back.

## Notes, Todos, and Follow-up

These three screens share the same layout: recordings are grouped by the
day they were made. Select a day to open it, and you'll see the individual
recordings inside — each showing a snippet of its transcript (or "Audio
only" if it hasn't been transcribed yet), its time, and its length. Tap
the Record button to go back from an opened day to the list of days, and
tap it again to return to Home. Holding the rocker's down-tilt also closes
an opened day.

What shows up where:

- **Notes** — everything tagged Note or Idea.
- **Todos** — everything tagged Task.
- **Follow-up** — anything you've flagged as a follow-up, whatever its tag,
  shown with its actual tag labeled on the row.

Selecting an item opens an actions menu. The exact options depend on the
screen:

| Action | Notes | Todos | Follow-up |
|---|:---:|:---:|:---:|
| Play recording *(only if audio still exists)* | ✓ | ✓ | ✓ |
| Transcribe *(only if there is audio but no transcript)* | ✓ | ✓ | ✓ |
| View details | ✓ | ✓ | ✓ |
| Follow up / Remove follow-up | ✓ | ✓ | — |
| Turn to task | ✓ | — | — |
| Complete / Mark incomplete | — | ✓ | — |
| Complete follow-up | — | — | ✓ |
| Archive now *(only once completed)* | — | ✓ | — |
| Delete | ✓ | ✓ | ✓ |

A couple of notes on these:

- **Turn to task** (on Notes) is how you promote a Note or Idea into a
  Todo after the fact, without re-recording it.
- **Complete follow-up** (on the Follow-up screen) is one-way — it marks
  the item done and clears the follow-up flag, rather than toggling back
  and forth.
- **Delete removes the recording for good** — there's no separate
  "archive vs. delete" distinction here; that's a different feature (see
  next).

### Transcribing audio-only recordings

An "Audio only" item can be sent for transcription again at any time, as
long as its audio is still on the SD card:

- **One item** — select it and choose **Transcribe**, or open **View
  details** and press **Transcribe** there. View details also shows why the
  last attempt failed.
- **All of them** — go to Settings and select **Transcribe all audio-only**.

If you're offline, or another transcription is running, the recordings are
queued and transcribed when possible.

### Archiving completed Todos

At the top of the Todos screen is a **Current / Archived** switch. Select
it and tilt the rocker to flip between the two views.

A completed Task doesn't disappear right away — it stays visible (checked
off) in Current for a while, so you can see what you've gotten done.
After it's been completed for a configurable number of days (7 by
default — see [Settings](#settings)), Folloup automatically **archives**
it: the audio recording is deleted to free up SD card space, but the
transcript text is kept, and the item moves to the Archived view where you
can still read it. You can also archive a completed item immediately with
**Archive now** from its actions menu, rather than waiting.

Un-completing an archived item (via "Mark incomplete") brings it back to
Current — but the deleted audio does not come back.

## Viewing a recording's details

"View details" opens the full transcript for a recording, scrollable if
it's long — select the scroll area and tilt the rocker to move through it
in 10% steps. Below that:

- **Edit topics** opens a checklist of your [topics](#topics) — select
  one to check or uncheck it, then select **Done** to save. Multiple
  topics can be checked at once.
- **Back** returns you to wherever you came from.
- The last button is either **Play** (if a transcript exists) or
  **Transcribe** (if it doesn't yet). If the transcript exists but the
  audio file itself is gone (for example, after archiving, or if you
  removed files over USB), this button disappears entirely rather than
  offering to play nothing.

## Topics

Topics are labels — a project name, say — you can attach to any Note, Idea,
or Todo, independent of its type (see [Recording a
thought](#recording-a-thought) for creating one by voice, and [Manage
topics](#manage-topics) for renaming/deleting one). The Home screen's
**Topics** item is where you browse by them:

1. Select a topic from the list.
2. You'll see everything tagged with it — Notes, Ideas, and Todos mixed
   together — grouped by day, the same way the Notes/Todos/Follow-up
   screens group their own timelines. Each row shows which type it is
   (Note/Idea/Task) so you can tell them apart.
3. Select an entry to open its [Details](#viewing-a-recordings-details).
4. **Back** returns you to the topic list.

If a topic has nothing tagged with it yet, you'll see "No entries tagged
with this topic yet."

## Summarize

Summarize gives you a Gemini-written recap of either your **Notes** or your
**Todos** — switch between the two with the segment control at the top,
the same style of switch used on the Todos screen. Press **Get summary**
to have Gemini generate a fresh one for whichever is selected; the result
appears in the scrollable area below (same 10%-step scrolling as the
Details page). If Gemini isn't connected yet, you'll see a prompt to set
it up instead of a summary.

## Books

Folloup can show EPUB books stored on the SD card.

### Adding books

1. Connect Folloup to your computer with a USB cable and choose
   **Settings → Storage → Enable OTG**. The card appears as a USB drive.
2. Copy your `.epub` files into the **books** folder. If the folder isn't
   there, open **Books** once on Folloup, or create it yourself. Files in
   folders inside **books** aren't listed.
3. Eject the drive on your computer, then choose **Disable OTG mode**.

The first visit to **Books** after adding files takes longer, because
Folloup reads each new book's title. The book you read last is at the top
and the rest are in alphabetical order. Up to 200 books are listed.

### Reading

Select a book to open it at the page where you left off.

| To do this | Use |
|---|---|
| Next page | Tilt the rocker down |
| Previous page | Tilt the rocker up |
| Keep turning pages | Hold the rocker up or down |
| Open the book menu | Press the rocker in |
| Go back to the list of books | Tap the Record button |
| Record a thought | Press and hold the Record button, as anywhere else |

Page turns make no sound. While you hold the rocker, each page appears in
full before the next, and the pages stop when you let go. The flash that
clears faint leftovers waits until then too, except in a long run. The bottom of the page shows which page of the current
section you're on and how far you are through the whole book. While you
record, it says "Recording" there instead. When the recording is saved you
stay in the book; its transcript doesn't open by itself, but you'll find it
in Notes or Todos as usual.

The book menu has:

- **Chapters** — jump to a chapter, starting from the one you're in. Long
  lists are split up, with **Earlier chapters** and **Later chapters** at
  the ends. Books without a table of contents don't have this item.
- **Text size** — Small, Medium, Large, or Extra large. It applies to
  every book.
- **Back to Books**.

Your place is saved a few seconds after you stop turning pages, and when
you leave the book or shut down. Folloup keeps it in a hidden `.folloup`
folder inside **books**; deleting that folder makes every book start from
the beginning.

### What it can't show

- **Copy-protected books** won't open. Most books from the big stores are
  protected; ones you download as plain EPUB files are not.
- **Pictures** are left out, and pages with only a picture are skipped.
- Books use Folloup's own font and layout, not the publisher's. Headings,
  bold, italics and lists are kept; **tables** become plain lines of text.
- The font covers languages written in Latin letters. Other scripts, such as
  Greek, Cyrillic or Chinese, and most math symbols show as empty boxes.

## Settings

Settings is a hub, like a phone's settings app: six headings, plus
two actions below them:

- **Network** — WiFi and Access Point.
- **Time** — timezone and clock.
- **Display** — how often the screen flashes to clean itself.
- **Storage** — SD card status and management.
- **Todos** — todo archiving.
- **Topics** — create, rename, and delete topics.
- **Transcribe all audio-only** — sends every recording that has audio but
  no transcript to be transcribed (see [Transcribing audio-only
  recordings](#transcribing-audio-only-recordings)).
- **Manual** — replays the first-time onboarding carousel.

The last two aren't headings — they're direct actions, since there's nothing
to configure on them.

Select a heading to open its page (Display opens a short menu instead).
Every one of those pages has its own
**Back** button at the bottom that returns you to this Settings hub, and
tapping the Record button does the same. The
footer's **Home** icon, on any of them, is different — it jumps straight
back to the Home screen, skipping the hub.

### Network

From the top:

1. **WiFi** — toggle WiFi on or off.
2. **Access Point** — toggle Folloup's own setup hotspot on or off.
3. A list of nearby networks — each row indicates whether it's open or
   password-protected, its signal strength, and whether it's the one
   you're currently connected to. Select a network, enter its password if
   it needs one (there's a show/hide toggle for what you've typed), and
   press **Connect**. If you're already connected to the highlighted
   network, that same button reads **Disconnect** instead. Use **Scan**
   to refresh the list.

### Time

Set your timezone from a picker, or enter the date and time by hand in the
fields provided (hour, minute, AM/PM, month, day, year). Press **Sync &
Save** when you're done — it both saves what you entered and re-syncs the
clock.

### Display

E-paper keeps faint leftovers of earlier screens, and a flash clears them.
Choose how often that happens:

- **Fast** — the fewest flashes, and the most leftovers. Good if flashing
  bothers you.
- **Balanced** — an occasional flash when you open a new screen. This is
  the default.
- **Crisp** — one flash every time the screen changes, for the cleanest
  image. Each change takes about twice as long.
- **Experimental: quickest** — each update finishes sooner. This is a trial:
  expect more leftovers, mostly where black turns white, and more so in a cold
  room. The screen flashes a little more often than in Balanced to clear them,
  and those flashes are no quicker. If the screen looks wrong, choose
  **Balanced**. If the screen stops responding to this mode, Folloup goes back
  to Balanced by itself until the next restart.

A check mark shows the current choice. A new choice takes effect right away
and is kept when you turn the device off. In every mode, moving a selection
stays quiet, apart from one flash after a long stretch on the same screen.
The longer, repeated flashing does not run while you are using Folloup.

### Storage

1. Free space and usage percent on the SD card (only shown when a card is
   inserted and mounted).
2. **Enable OTG** — mounts the SD card as a USB drive on a computer you've
   connected via USB-C, so you can pull files off directly. While this is
   active, the card is unavailable to Folloup itself, and you'll need to
   explicitly **Disable OTG mode** to get it back (there's no accidental
   way out of this while the cable's connected — that's intentional, so
   Folloup doesn't touch the card while your computer has it mounted).
   Recordings still waiting to be transcribed wait until you do.
3. **Format SD** — erases the SD card completely. Folloup asks you to
   confirm ("Formatting the SD card will erase everything on the card") —
   there's no undo once you confirm.

### Todos

**Archive todos after** — how many days a completed Todo stays in the
active list before auto-archiving (see [Archiving completed
Todos](#archiving-completed-todos)). Choices are 7, 14, 30, 60, or 90
days, or **Never** to turn off automatic archiving entirely (you can
still archive individual items manually). Default is 7 days.

### Manage topics

Create, rename, and delete [topics](#topics) — labels you can use to group
notes, ideas, and todos across a project, independent of their Note/Idea/Todo
type. Three are there from the start (**Home**, **Car**, **Shopping**) so the
list isn't empty on first boot; rename or delete them like any topic you add
yourself. You can also create a topic by voice without coming here at
all — see the **Topic** tag option in [Recording a
thought](#recording-a-thought).

- **New topic** — opens the keyboard to type a name.
- Select an existing topic to **Rename** (opens the keyboard) or
  **Delete** it. Deleting asks you to confirm; anything already
  tagged with that topic simply loses
  it, keeping any other topics it has.

## Locking, sleep, and battery

**Locking**: a short press of PWR locks the screen. Locking also puts the
display straight to sleep — it doesn't wait out the usual inactivity
timer — so a locked device you drop in a pocket or bag goes dark right
away rather than staying lit for a few more minutes. The frozen screen
you'll see while locked is a quick summary of your pending Todos (see
below), not a clock.

While locked, **jostling the device does not wake it** — only a real
button press does. This is deliberate: motion alone (walking, being carried
in a bag) is ignored so a locked device doesn't keep flashing itself awake.

**Unlocking**: press PWR again. It lands you straight back on the screen you
locked from, an open book included, in one step.

**The lock screen itself** shows, at a glance:
- The current weekday and date.
- A **"TO-DO"** heading — or **"TO-DO - N PENDING"** if you have pending
  Todos — followed by up to five of them (anything flagged as a
  follow-up is shown first). If there are more than five, you'll see a
  "+N more pending" line instead of a longer list. If you're all caught
  up, it just says so.

**Auto-sleep** (when you're not locked, but the device has just been left
alone): after about 3 minutes without motion or a button press, the screen
goes to sleep —
it freezes on whatever was last shown rather than blanking, so it still
reads as "resting," not "off" or broken. After about 30 minutes of
continued inactivity, the device goes into a deeper low-power sleep and
disconnects WiFi; press the Record button or PWR to wake it back up.

## Shutting down and charging

**Shutting down**: hold PWR for about a second. A confirmation appears —
"Your device will power off. Do you want to continue?" — with **Cancel**
and **Shut down** options. Confirming powers the device off. If it's
plugged into USB power at the time, it'll actually stay on until you
unplug the cable — shutting down and unplugging together is what fully
powers it off on external power.

As a last resort, **holding PWR continuously for 6 seconds cuts power
immediately**, regardless of what the screen is doing — useful if the
device is ever unresponsive.

**Charging**: plug in via USB-C. The status bar shows your battery
percentage and a charging indicator while power is connected.

## Tips and things that surprise people

- **Recordings stop at 10 minutes**, and you have to hold the button for
  the whole recording.
- **Discard really discards** — the file is deleted from the SD card, not
  moved to the trash folder.
- **A `take_….wav` file in the card's `recordings` folder** is a recording
  that was never tagged, for example because the power went out.
- **"Task" is what "Todos" means** — if you're looking for the tag that
  puts something on your Todos list, it's called Task in the tagging
  menu.
- **Archiving isn't deleting** — an archived Todo's transcript stays
  readable in the Archived view; only its audio goes away, and only after
  it's already been marked complete for a while (or you archive it
  yourself).
- **A locked, sleeping screen isn't broken** — e-paper stays on whatever
  it last drew when it sleeps; that's expected, not a bug.
