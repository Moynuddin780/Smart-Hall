"""Teachers who live in the hall, hall-wise support staff, and complaints routed by category to the people who solve them."""
import io
from datetime import date, datetime, time as dtime

from conftest import login, make_student, set_pref


def jpeg(color='red'):
    from PIL import Image
    buf = io.BytesIO()
    Image.new('RGB', (80, 60), color).save(buf, 'JPEG')
    return buf.getvalue()


def make_teacher(server, tid='T-101', name='Dr. Rafiq Ahmed', hall='male', room='101', designation='Assistant Professor'):
    r = server.superadmin().post('/teachers/add', data={'student_id': tid, 'full_name': name, 'room_no': room,
                                                        'department': 'CSE', 'designation': designation, 'hall': hall})
    assert r.status_code == 302, r.text[:500]
    server.exec('UPDATE users SET must_change_password = 0 WHERE username = ?', tid)
    return server.sql('SELECT s.id, s.user_id, s.meal_id, u.role, u.designation FROM student_profiles s '
                      'JOIN users u ON u.id = s.user_id WHERE s.student_id = ?', tid)[0]


def make_staff(server, username, role='support', hall='male', designation='Electrician', cats=()):
    data = {'username': username, 'full_name': username.replace('_', ' ').title(), 'role': role, 'hall': hall,
            'password': 'secret123', 'designation': designation, 'cats_present': '1'}
    if cats:
        data['cats'] = list(cats)
    r = server.superadmin().post('/staff/add', data=data)
    assert r.status_code == 302, r.text[:500]
    return server.sql('SELECT id FROM users WHERE username = ?', username)[0]['id']


def inbox(server, uid):
    return [r['title'] for r in server.sql('SELECT title FROM notifications WHERE user_id = ? ORDER BY id', uid)]


# ─────────────────────────── teachers ───────────────────────────
def test_teacher_account_portal_and_meals(server):
    t = make_teacher(server)
    assert (t['role'], t['designation'], t['meal_id']) == ('teacher', 'Assistant Professor', 'MT101')
    assert make_teacher(server, 'T-102', 'Dr. Nasrin Sultana', hall='female', room='12', designation='Lecturer')['meal_id'] == 'FT101'
    assert make_teacher(server, 'T-103', 'Dr. Kamal Hossain', room='102')['meal_id'] == 'MT102'
    make_student(server, '701', 'Rahim Uddin')

    # teachers and students have their own lists; the hall admin sees only the own hall
    adm = server.client()
    login(adm, 'male_admin1', 'male@2024')
    page = adm.get('/teachers/').text
    assert 'Dr. Rafiq Ahmed' in page and 'Rahim Uddin' not in page and 'Dr. Nasrin' not in page
    assert 'Dr. Rafiq Ahmed' not in adm.get('/students/').text
    detail = adm.get(f"/students/{t['id']}").text
    assert 'Teacher ID' in detail and 'Assistant Professor' in detail

    # the teacher signs in to the resident portal (meal planner, profile, complaints) — no staff pages
    c = server.client()
    r = login(c, 'T-101', 'T-101')
    assert 'Meal Planner' in r.text and 'Assistant Professor' in r.text
    assert 'Teacher ID' in c.get('/me/profile').text
    assert c.get('/students/').status_code == 302 and c.get('/complaints/').status_code == 302
    assert c.get('/complaints/mine').status_code == 200

    # meals: teachers are counted for the kitchen and shown apart at the counter
    d = date.today()
    set_pref(server, t['user_id'], d, 'lunch', False)
    srv = server.client()
    login(srv, 'serve_male', 'serve@2024')
    home = srv.get('/serve/').text
    assert "Teachers' meals today" in home and 'Dr. Rafiq Ahmed' in home and 'Dr. Kamal Hossain' in home and 'Dr. Nasrin' not in home
    j = srv.get('/serve/lunch/lookup?q=MT101').get_json()
    assert j['results'][0]['teacher'] is True and j['results'][0]['designation'] == 'Assistant Professor'
    assert j['results'][0]['meal_on'] is False
    lunch = srv.get('/serve/lunch/feed').get_json()
    assert lunch['stats']['planned'] == 2 and lunch['stats']['teachers'] == 1     # Rahim + Dr. Kamal (Dr. Rafiq is OFF)
    by = {x['name']: x for x in lunch['teachers']}
    assert by['Dr. Rafiq Ahmed']['on'] is False and by['Dr. Kamal Hossain']['on'] is True
    dinner = srv.get('/serve/dinner/feed').get_json()
    assert dinner['stats']['planned'] == 3 and dinner['stats']['teachers'] == 2

    # the teacher turns dinner off from the portal
    r = c.post('/me/meals', json={'date': date.fromordinal(d.toordinal() + 2).isoformat(), 'meal': 'dinner', 'value': False})
    assert r.get_json()['ok'] is True


def test_curfew_alerts_skip_teachers(server):
    make_teacher(server)
    make_student(server, '702', 'Late Student')
    server.clock(datetime.combine(date.today(), dtime(23, 40)))
    a = server.client()
    login(a, 'male_admin1', 'male@2024')
    for sid in ('T-101', '702'):
        assert a.post('/gate/male/manual', json={'student_id': sid, 'direction': 'in'}).get_json()['status'] == 'ok'
    titles = [r['title'] for r in server.sql('SELECT title FROM alerts')]
    assert len(titles) == 1 and 'Late Student' in titles[0]
    server.clock(None)


def test_teachers_permission_is_separate(server):
    t = make_teacher(server)
    pid, _, _ = make_student(server, '703')
    sa = server.superadmin()
    # the provost may see students but not teachers
    r = sa.post('/admin/permissions/role', json={'role': 'provost', 'levels': {'teachers': 0}})
    assert r.status_code == 200, r.text[:300]
    pv = server.client()
    login(pv, 'provost_male', 'provost@2024')
    assert pv.get(f'/students/{pid}').status_code == 200
    assert pv.get(f"/students/{t['id']}").status_code == 403
    assert pv.get('/teachers/').status_code == 302


# ─────────────────────────── complaints ───────────────────────────
def test_complaints_go_to_the_people_who_solve_the_category(server):
    elec = make_staff(server, 'electrician_m', designation='Electrician', cats=['electrical', 'lift'])
    elec_f = make_staff(server, 'electrician_f', hall='female', designation='Electrician', cats=['electrical'])
    assert server.sql("SELECT COUNT(*) n FROM complaint_handlers WHERE user_id = ?", elec)[0]['n'] == 2
    pid, uid, _ = make_student(server, '801', 'Karim')
    s = server.client()
    login(s, '801', '801')

    # one submission, two problems: each becomes its own complaint
    r = s.post('/complaints/mine', data={'cats': ['electrical', 'plumbing'], 'd_electrical': 'Fan not working\nSince yesterday',
                                         'urgent_electrical': 'on', 'd_plumbing': 'Tap is leaking', 'loc_plumbing': '3rd floor washroom'},
               files={'ph_electrical': ('fan.jpg', jpeg())}, follow_redirects=True)
    assert '2 complaints submitted' in r.text
    rows = {x['category']: x for x in server.sql('SELECT * FROM complaints ORDER BY id')}
    e, p = rows['electrical'], rows['plumbing']
    assert (e['subject'], e['priority'], e['location']) == ('Fan not working', 'urgent', 'Room 207')
    assert (p['subject'], p['priority'], p['location']) == ('Tap is leaking', 'normal', '3rd floor washroom')
    assert e['photo'] and server.sql('SELECT COUNT(*) n FROM complaint_photos WHERE complaint_id = ?', e['id'])[0]['n'] == 1

    # the electrician of the male hall is notified, the female hall's is not; nobody solves plumbing → hall admins
    assert any('Fan not working' in t for t in inbox(server, elec))
    assert not inbox(server, elec_f)
    admin1 = server.sql("SELECT id FROM users WHERE username = 'male_admin1'")[0]['id']
    assert any('No solver for' in t and 'Tap is leaking' in t for t in inbox(server, admin1))

    # the electrician's task list: only electrical complaints of the own hall
    el = server.client()
    login(el, 'electrician_m', 'secret123')
    tasks = el.get('/complaints/tasks').text
    assert 'Fan not working' in tasks and 'Tap is leaking' not in tasks
    assert el.get(f"/complaints/{e['id']}").status_code == 200
    assert el.get(f"/complaints/{p['id']}").status_code == 403
    assert el.get(f"/complaints/{e['id']}/photo").mimetype == 'image/jpeg'
    elf = server.client()
    login(elf, 'electrician_f', 'secret123')
    assert elf.get(f"/complaints/{e['id']}").status_code == 403
    assert 'Fan not working' not in elf.get('/complaints/tasks').text

    # in process, then solved with a photo of the repair → the student hears both
    el.post(f"/complaints/{e['id']}/task", data={'status': 'in_progress'})
    r = el.post(f"/complaints/{e['id']}/task", data={'status': 'resolved', 'note': 'Changed the capacitor'},
                files={'photos': ('after.jpg', jpeg('green'))})
    assert r.status_code == 302
    c = server.sql('SELECT * FROM complaints WHERE id = ?', e['id'])[0]
    assert c['status'] == 'resolved' and c['handled_by'] == elec and c['resolved_at']
    assert server.sql("SELECT COUNT(*) n FROM complaint_photos WHERE complaint_id = ? AND kind = 'fix'", e['id'])[0]['n'] == 1
    titles = inbox(server, uid)
    assert 'In process: Fan not working' in titles and '✅ Solved: Fan not working' in titles
    msg = server.sql("SELECT message FROM notifications WHERE user_id = ? AND title LIKE '✅%'", uid)[0]['message']
    assert 'Electrician' in msg and 'Changed the capacitor' in msg
    assert 'Fan not working' in el.get('/complaints/tasks?tab=solved').text

    # a handler cannot use the hall-office update, and cannot solve other categories
    assert el.post(f"/complaints/{p['id']}/task", data={'status': 'resolved'}).status_code == 403
    assert el.post(f"/complaints/{p['id']}/update", data={'status': 'resolved'}).status_code == 302
    assert server.sql('SELECT status FROM complaints WHERE id = ?', p['id'])[0]['status'] == 'pending'

    # the hall admin and the provost see every category; the provost cannot change routing
    for user, pw in (('male_admin1', 'male@2024'), ('provost_male', 'provost@2024')):
        m = server.client()
        login(m, user, pw)
        page = m.get('/complaints/?status=all').text
        assert 'Fan not working' in page and 'Tap is leaking' in page and 'Electrical' in page
        assert m.get('/complaints/routing').status_code == 200
    pv = server.client()
    login(pv, 'provost_male', 'provost@2024')
    assert pv.post('/complaints/routing', data={'hall': 'male', 'action': 'add', 'category': 'plumbing', 'user_id': elec}).status_code == 403
    assert server.sql("SELECT COUNT(*) n FROM complaint_handlers WHERE category = 'plumbing'")[0]['n'] == 0


def test_routing_page_bulk_solve_and_reassign(server):
    plumber = make_staff(server, 'plumber_m', designation='Plumber')
    cook = server.sql("SELECT id FROM users WHERE username = 'cook_male'")[0]['id']
    t = make_teacher(server)
    c = server.client()
    login(c, 'T-101', 'T-101')
    for text in ('Basin blocked', 'Shower broken'):
        c.post('/complaints/mine', data={'cats': ['plumbing'], 'd_plumbing': text})
    c.post('/complaints/mine', data={'cats': ['food_quality'], 'd_food_quality': 'Rice was undercooked'})
    assert server.sql("SELECT COUNT(*) n FROM complaints WHERE user_id = ?", t['user_id'])[0]['n'] == 3

    # the hall admin routes plumbing to the plumber: the waiting complaints show up in the plumber's tasks
    a = server.client()
    login(a, 'male_admin1', 'male@2024')
    a.post('/complaints/routing', data={'hall': 'male', 'action': 'add', 'category': 'plumbing', 'user_id': plumber})
    assert any('You now solve' in x for x in inbox(server, plumber))
    # the female hall's routing is not the male admin's to change
    assert a.post('/complaints/routing', data={'hall': 'female', 'action': 'add', 'category': 'plumbing', 'user_id': plumber}).status_code == 403
    assert server.sql("SELECT COUNT(*) n FROM complaint_handlers WHERE hall = 'female'")[0]['n'] == 0

    pl = server.client()
    login(pl, 'plumber_m', 'secret123')
    tasks = pl.get('/complaints/tasks').text
    assert 'Basin blocked' in tasks and 'Shower broken' in tasks and 'Rice was undercooked' not in tasks
    ids = [str(x['id']) for x in server.sql("SELECT id FROM complaints WHERE category = 'plumbing'")]
    r = pl.post('/complaints/tasks/solve', data={'ids': ids, 'note': 'Pipes cleaned'}, follow_redirects=True)
    assert '2 complaint(s) marked solved' in r.text
    assert {x['status'] for x in server.sql("SELECT status FROM complaints WHERE category = 'plumbing'")} == {'resolved'}
    assert sum('✅ Solved' in x for x in inbox(server, t['user_id'])) == 2

    # the hall admin gives the food complaint to the cook (no team for Food Quality yet)
    food = server.sql("SELECT id FROM complaints WHERE category = 'food_quality'")[0]['id']
    a.post(f'/complaints/{food}/update', data={'status': 'pending', 'priority': 'high', 'category': 'food_quality', 'assigned_to': str(cook)})
    assert server.sql('SELECT assigned_to FROM complaints WHERE id = ?', food)[0]['assigned_to'] == cook
    assert any('moved to you' in x for x in inbox(server, cook))
    ck = server.client()
    login(ck, 'cook_male', 'cook@2024')
    assert 'Rice was undercooked' in ck.get('/complaints/tasks').text
    # the resident reopens a solved one: back to the plumber
    sid = int(ids[0])
    r = c.post(f'/complaints/{sid}/reopen', data={'note': 'Still blocked'}, follow_redirects=True)
    assert 'reopened' in r.text
    assert any('Reopened' in x for x in inbox(server, plumber))
    # removing the plumber sends plumbing back to the hall office
    a.post('/complaints/routing', data={'hall': 'male', 'action': 'remove', 'category': 'plumbing', 'user_id': plumber})
    assert 'Basin blocked' not in pl.get('/complaints/tasks').text


def test_staff_page_is_hall_wise(server):
    make_staff(server, 'electrician_m', designation='Electrician', cats=['electrical'])
    make_staff(server, 'cleaner_f', hall='female', designation='Cleaner', cats=['cleaning', 'washroom'])
    sa = server.superadmin()
    page = sa.get('/staff/').text
    secs = page.split('<section class="staff-hall">')[1:]
    assert len(secs) == 3 and 'Male Hall' in secs[0] and 'Female Hall' in secs[1] and 'All halls' in secs[2]
    assert 'electrician_m' in secs[0] and 'cleaner_f' in secs[1] and 'registrar' in secs[2]
    assert '🧹 Cleaning' in secs[1] and '🚻 Washroom' in secs[1]
    # a hall admin manages support staff of the own hall only
    a = server.client()
    login(a, 'male_admin1', 'male@2024')
    page = a.get('/staff/').text
    assert 'electrician_m' in page and 'cleaner_f' not in page
    r = a.post('/staff/add', data={'username': 'plumber_x', 'full_name': 'Plumber X', 'role': 'support', 'password': 'secret123',
                                   'designation': 'Plumber', 'cats_present': '1', 'cats': ['plumbing']})
    assert r.status_code == 302
    row = server.sql("SELECT hall, designation FROM users WHERE username = 'plumber_x'")[0]
    assert (row['hall'], row['designation']) == ('male', 'Plumber')
    assert [dict(r) for r in server.sql("SELECT hall, category FROM complaint_handlers "
                                        "WHERE user_id = (SELECT id FROM users WHERE username = 'plumber_x')")] == [{'hall': 'male', 'category': 'plumbing'}]
    # support staff land on their tasks
    s = server.client()
    r = login(s, 'plumber_x', 'secret123')
    assert 'My complaint tasks' in r.text
