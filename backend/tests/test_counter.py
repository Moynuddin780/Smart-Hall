"""Meal counter screens: the counter camera shows the nearest student with meal ON / OFF, manual search, serving.

The camera tests replay photos through the test frame source (like test_camera_pipeline.py) and need a face
engine and the sample photos in data/faces; the rest runs without a camera.
"""
import os
import shutil
import time
from datetime import date

import pytest

from conftest import SAMPLES, at, login, make_student, set_pref
from test_camera_pipeline import A_DIR, B_DIR, HAVE_ENGINE, photo, source, wait_for

needs_engine = pytest.mark.skipif(
    not HAVE_ENGINE or not all(os.path.isdir(os.path.join(SAMPLES, d)) for d in (A_DIR, B_DIR)),
    reason='needs a face engine and sample photos in data/faces')


def serve_client(server):
    c = server.client()
    login(c, 'serve_male', 'serve@2024')
    return c


def test_starter_dining_cameras_become_two_counters(server):
    rows = {r['slot']: r for r in server.sql("SELECT slot, purpose, counter_no, label FROM camera_configs WHERE hall = 'male'")}
    assert (rows['dining_1']['purpose'], rows['dining_1']['counter_no'], rows['dining_1']['label']) == ('counter', 1, 'Meal Counter 1')
    assert (rows['dining_2']['purpose'], rows['dining_2']['counter_no']) == ('counter', 2)
    assert rows['dining_3']['purpose'] == 'dining' and rows['dining_4']['purpose'] == 'dining'
    # the setup page can add another counter, and refuses a second camera for the same counter
    sa = server.superadmin()
    r = sa.post('/cameras/setup/save', json={'hall': 'male', 'purpose': 'counter', 'counter_no': 1}).get_json()
    assert r['ok'] is False and 'Counter 1' in r['msg']
    r = sa.post('/cameras/setup/save', json={'hall': 'male', 'purpose': 'counter', 'counter_no': 3}).get_json()
    assert r['ok'] and r['camera']['counter_no'] == 3 and r['camera']['label'] == 'Meal Counter 3'


def test_counter_screen_manual_search_and_serving(server):
    pid, uid, mid = make_student(server, '901', 'Karim Hossain')
    pid2, uid2, mid2 = make_student(server, '902', 'Rafiq Islam')
    set_pref(server, uid2, date.today(), 'lunch', False)
    server.clock(at(13, 20))
    d = serve_client(server)
    assert d.get('/counter/').status_code == 200
    page = d.get('/counter/male/1')
    assert page.status_code == 200 and 'Counter 1' in page.text and 'keyboard' in page.text.lower()
    assert d.get('/counter/female/1').status_code == 403            # the other hall's counter
    st = d.get('/counter/male/1/state').get_json()
    assert st['meal']['key'] == 'lunch' and st['meal']['serving'] and st['session_open'] is False and st['can_start']
    assert st['camera'] and st['camera']['label'] == 'Meal Counter 1' and st['people'] == []

    res = d.get(f'/counter/male/1/lookup?q={mid}').get_json()['results']
    assert len(res) == 1 and res[0]['name'] == 'Karim Hossain' and res[0]['status'] == 'on' and res[0]['room'] == '207'
    assert d.get(f'/counter/male/1/lookup?q={mid2}').get_json()['results'][0]['status'] == 'off'

    # serving needs the meal started
    r = d.post('/counter/male/1/serve', json={'profile_id': pid})
    assert r.status_code == 409 and r.get_json()['need_start']
    assert d.post('/counter/male/1/start').get_json()['ok']
    r = d.post('/counter/male/1/serve', json={'profile_id': pid}).get_json()
    assert r['ok'] and r['person']['status'] == 'served' and r['stats']['served'] == 1
    rec = server.sql('SELECT * FROM meal_records WHERE user_id = ?', uid)[0]
    assert rec['method'] == 'counter' and rec['notes'].startswith('Counter 1') and rec['entitled'] == 1
    assert d.post('/counter/male/1/serve', json={'profile_id': pid}).status_code == 409      # already served
    # meal OFF: only as extra
    r = d.post('/counter/male/1/serve', json={'profile_id': pid2})
    assert r.status_code == 409 and 'OFF' in r.get_json()['msg']
    assert d.post('/counter/male/1/serve', json={'profile_id': pid2, 'extra': True}).get_json()['ok']
    assert server.sql('SELECT entitled FROM meal_records WHERE user_id = ?', uid2)[0]['entitled'] == 0
    # undo my own mark
    assert d.post(f"/counter/male/1/undo/{rec['id']}").get_json()['ok']
    assert d.get(f'/counter/male/1/lookup?q={mid}').get_json()['results'][0]['status'] == 'on'
    # the cook may not open counter screens; the hall admin may
    ck = server.client()
    login(ck, 'cook_male', 'cook@2024')
    assert ck.get('/counter/male/1').status_code == 302
    a = server.client()
    login(a, 'male_admin1', 'male@2024')
    assert a.get('/counter/male/2/state').get_json()['ok']
    assert a.get('/counter/live?hall=male').status_code == 200
    live = a.get('/counter/live/state?hall=male').get_json()
    assert [c['purpose'] for c in live['cameras']] == ['counter', 'counter', 'dining', 'dining']
    server.clock(None)


@needs_engine
def test_counter_camera_shows_the_nearest_student(server, tmp_path):
    from PIL import Image
    for sid, name, src in (('2154901129', 'Moynuddin Al Masum', A_DIR), ('2214881001', 'Hasibur Rahman Siam', B_DIR)):
        make_student(server, sid, name)
        dest = server.data / 'faces' / src
        dest.mkdir(parents=True, exist_ok=True)
        for f in os.listdir(os.path.join(SAMPLES, src)):
            if f.startswith('img'):
                shutil.copy(os.path.join(SAMPLES, src, f), dest)
    b_uid = server.sql("SELECT id FROM users WHERE username = '2214881001'")[0]['id']
    set_pref(server, b_uid, date.today(), 'lunch', False)
    # one frame with both: A close to the camera (big), B behind (small)
    a_img, b_img = Image.open(photo(A_DIR)).convert('RGB'), Image.open(photo(B_DIR)).convert('RGB')
    canvas = Image.new('RGB', (1600, 900), (90, 90, 90))
    a_big = a_img.resize((int(a_img.width * 900 / a_img.height), 900))          # fills the height: close to the camera
    b_small = b_img.resize((int(b_img.width * 330 / b_img.height), 330))        # a third of it: further back
    canvas.paste(a_big, (60, 0))
    canvas.paste(b_small, (1150, 300))
    both = str(tmp_path / 'both.jpg')
    canvas.save(both, quality=92)

    server.clock(at(13, 15))
    source(server, [(both, 400)])
    a = server.client()
    login(a, 'male_admin1', 'male@2024')
    assert a.post('/cameras/dining/male/dining_1/start').get_json()['status'] == 'started'
    d = serve_client(server)
    st = wait_for(lambda: (lambda s: s if len(s['people']) >= 2 else None)(d.get('/counter/male/1/state').get_json()), timeout=90)
    assert st and st['camera']['state'] == 'live'
    first, second = st['people'][0], st['people'][1]
    assert first['student_id'] == '2154901129' and first['status'] == 'on'          # nearest = biggest face
    assert second['student_id'] == '2214881001' and second['status'] == 'off'
    assert first['size'] > second['size']
    live = a.get('/counter/live/state?hall=male').get_json()
    assert live['on'] == 1 and live['off'] == 1
    assert a.post('/cameras/dining/male/dining_1/stop').get_json()['status'] == 'stopped'
    server.clock(None)


@needs_engine
def test_dining_area_camera_lists_meal_off_students_and_links_ai_activity(server, tmp_path):
    from test_cameras_ai_perms import HAVE_ONNX, fake_model, upload
    if not HAVE_ONNX:
        pytest.skip('needs the onnx Python package')
    src = A_DIR
    make_student(server, '2154901129', 'Moynuddin Al Masum')
    dest = server.data / 'faces' / src
    dest.mkdir(parents=True, exist_ok=True)
    for f in os.listdir(os.path.join(SAMPLES, src)):
        if f.startswith('img'):
            shutil.copy(os.path.join(SAMPLES, src, f), dest)
    uid = server.sql("SELECT id FROM users WHERE username = '2154901129'")[0]['id']
    set_pref(server, uid, date.today(), 'lunch', False)
    # a trained model that sees "eating" over the whole picture: it belongs to the one recognised student
    sa = server.superadmin()
    up = upload(sa, fake_model(str(tmp_path / 'eat.onnx'), [[0, 0, 64, 64, 0.9, 0], [10, 10, 30, 50, 0.30, 1]]), 'Eating.onnx')
    mid = sa.post('/ai/models/add', json={'file': up['file'], 'name': 'Eating', 'task': 'detect', 'labels': "names: ['eating', 'takeaway']",
                                          'threshold': 0.5}).get_json()['model']['id']
    cam = server.sql("SELECT id FROM camera_configs WHERE hall = 'male' AND slot = 'dining_3'")[0]['id']
    r = sa.post('/cameras/setup/save', json={'id': cam, 'models': [{'model_id': mid, 'enabled': True, 'watch_labels': 'eating',
                                                                   'interval_ms': 200, 'min_hits': 2, 'cooldown_s': 3600}]}).get_json()
    assert r['ok'] and r['camera']['purpose'] == 'dining'
    server.clock(at(13, 15))
    source(server, [(photo(src), 600)])
    a = server.client()
    login(a, 'male_admin1', 'male@2024')
    assert a.post('/cameras/dining/male/dining_3/start').get_json()['status'] == 'started'
    visit = wait_for(lambda: server.sql('SELECT * FROM dining_visits WHERE user_id = ? AND snapshot IS NOT NULL', uid), timeout=90)
    assert visit and visit[0]['entitled'] == 0 and visit[0]['meal_type'] == 'lunch'
    ev = wait_for(lambda: server.sql('SELECT * FROM ai_events WHERE user_id = ?', uid), timeout=60)
    assert ev and ev[0]['label'] == 'eating' and ev[0]['meal_type'] == 'lunch' and ev[0]['snapshot']
    a.post('/cameras/dining/male/dining_3/stop')

    page = a.get('/counter/watch?meal=lunch').text
    assert 'Moynuddin Al Masum' in page and 'Came to dining with the meal OFF' in page and 'eating' in page
    assert a.get(f"/counter/watch/visit/{visit[0]['id']}/snap.jpg").data[:2] == b'\xff\xd8'
    assert a.get(f"/counter/watch/event/{ev[0]['id']}/snap.jpg").data[:2] == b'\xff\xd8'
    pid = server.sql('SELECT id FROM student_profiles WHERE user_id = ?', uid)[0]['id']
    assert 'Dining activity' in a.get(f'/students/{pid}').text
    d = serve_client(server)                                 # the meal server has no dining watch
    assert d.get('/counter/watch').status_code == 302
    server.clock(None)
