# User guide

[← Back to README](../README.md) · [Architecture](architecture.md) · [Deployment](deployment.md) · [Configuration](configuration.md) · [Cameras & AI](cameras-and-ai.md) · [Operations](operations.md)

---

## How the meal workflow runs

```
Resident plans meals ──(locks 02:00 AM)──► Kitchen count is final ──► Distributor opens the meal
   (ON by default)                          Cook + Hall Admin see it     face on the counter screen, or Meal ID
                                                                         counts: ON / served / remaining / extra
```

- **Dining hours:** Breakfast 8:00–10:00, Lunch 1:00–3:00 PM, Dinner 8:00–10:00 PM (changeable in *System Settings*, for example for Ramadan).
- **Deadline:** a day's three meals lock at **2:00 AM** that night (changeable in *System Settings*).
- Residents plan 7 days ahead, or switch meals OFF for up to 30 days with the *Going home?* form. Hall admins can override any resident's meals.
- **Meal ID:** `M1001…` in the male hall, `F1001…` in the female hall, `MT101` / `FT101` for teachers. Typing the digits is enough at the counter. Print ID cards from *Meal ID Cards*.
- **The counter** opens 30 minutes before a meal and closes 30 minutes after it. A resident is served once per meal; a resident whose meal is OFF only as a flagged **Extra**. Distributors can undo their own marks for 15 minutes.
- **Food routine:** each hall has a weekly routine (Saturday–Friday × breakfast / lunch / dinner) on every dashboard. The kitchen board can post a one-day special menu.
- *Monthly Statement* shows each resident's billable meals against the meals actually taken, with CSV export.

## Counter screens and dining live

<p align="center">
  <img src="media/screenshots/04-meal-counter.jpg" alt="Counter screen" width="49%">
  <img src="media/screenshots/05-dining-live.jpg" alt="Dining live" width="49%">
</p>

**Counter screens** (`/counter/`). Each hall's dining area has meal-counter cameras that watch the serving points, and dining-area cameras that watch the hall. Open `/counter/<hall>/<n>` on the big monitor of counter *n* (full-screen button).

* The counter camera recognises everyone in front of it. The **nearest face** (the biggest) is shown with photo, Student / Teacher ID, room, department and a large **MEAL ON / MEAL OFF / ALREADY SERVED**.
* When someone clearly closer steps in, the screen switches to them. Tapping a face in the queue, or searching with the on-screen keyboard, picks someone by hand.
* **Serve** records the meal. The camera never marks meals by itself.

**Dining live** (`/counter/live`) shows all dining-area cameras with every recognised face boxed as `name | meal ID  ON` (white) or `OFF` (red), and who is in the dining area now.

**Dining watch** (`/counter/watch`, hall admin / provost / registrar). A resident whose meal is OFF but who was seen in the dining area is listed per meal, with the camera's picture of them (kept 90 days) and whether the counter served them as extra.

## Meal rate and bills

| Charge to | Use for | Shared by |
|---|---|---|
| Breakfast / Lunch / Dinner | fish, meat, vegetables bought for that meal | the meals of that meal time on that date |
| Whole day | spices or items used all day | every meal of that date |
| Whole month | rice, oil, gas, cook and staff pay | every meal of the month |

- **Meal rate** = that meal's cost ÷ its meals + the day's cost ÷ that day's meals + the month's cost ÷ all meals of the month.
- A resident is billed for every meal that was **ON**, plus any Extra they were served. An optional fixed charge per resident can be added for a month. Payments (cash, bKash, Nagad …) are recorded in *Meal Bills*.
- **Close the month** when all costs are in: costs lock, bills become final and every resident gets the bill in the inbox. A closed month can be reopened.

## Complaints

<p align="center"><img src="media/screenshots/08-complaints.jpg" alt="Complaints on the phone" width="260"></p>

Residents tick every problem on `/complaints/mine`: Electrical, Plumbing, Internet, Furniture, Lift, Water Filter, Food Quality, Dining Service, Washroom, Cleaning, Canteen, Sports Play Ground, Common Room, Indoor Play Ground, TV Room, Reading Room, Mosque, Civil Work (and Other). They write the details in the box that opens and add up to 4 photos each (shrunk on the phone before upload).

* Every ticked problem becomes its own complaint and goes to the people who solve that category in the hall. **Complaint Routing** (`/complaints/routing`, hall admin) picks them per hall, or the staff form ticks the categories a support-staff account solves.
* They get a notification, work from **My Tasks** (`/complaints/tasks`), and tick one or many as solved (with a note and an "after" photo). The resident is notified.
* A category nobody solves goes to the hall admins. The hall office list shows every category with open / solved counts and who solves it, can move a complaint to another category or give it to one person, and exports to CSV.
* Residents can reopen a solved complaint within 7 days.

## Teachers

`/teachers/` (hall admins edit, provost and registrar view; feature *Teachers* on the Permissions page). 4–8 teachers per hall live with the students. A teacher has the same resident record as a student (Teacher ID, room, department, face photos for the gate and dining cameras) plus a designation.

Teachers sign in with their Teacher ID, plan their meals, see their bill and send complaints exactly like students. They are counted for cooking and billing; the curfew alert does not apply to them. The meal server's page lists every teacher with breakfast / lunch / dinner ON / OFF (and served), and the counter shows a teachers' strip for the running meal.

## Sign-up and password reset

<p align="center">
  <img src="media/screenshots/09-sign-up.jpg" alt="Sign up" width="300">
  <img src="media/screenshots/10-otp-reset.jpg" alt="Enter the code" width="300">
</p>

**Sign up** (`/register`). Only residents the hall office has already added (seat allotted) can create an account:

1. The resident chooses the hall and types the Student ID (or Teacher ID) and, when the office has set one, the room number.
2. These must match the hall's record. A resident who is not on the list is told to contact the hall office. Each resident can register only once.
3. They add a mobile number and / or an e-mail (used for password reset codes) and choose a password.

**Forgot password** (`/forgot-password`):

1. The resident types the Student ID or Meal ID and picks e-mail or SMS. The page shows only a masked address (`t*****@example.com`), so nobody can probe who is registered.
2. A 6-digit code arrives, valid for **10 minutes**.
3. They enter the code and a new password. The old password keeps working until the code is used.

The e-mail and SMS channels are set up in [Configuration](configuration.md#password-reset-codes-e-mail--sms). The super admin can always set a password from the server with `smarthall reset-password <user>`.

## Notice board

Super admin, hall admins, provost and registrar post programmes and announcements (date, venue, PDF or image). Notices appear on every dashboard of the hall.
