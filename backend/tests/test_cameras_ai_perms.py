"""Cameras at any location, AI models per camera, AI events, permissions dashboard, custom roles, activity log."""
import os
import time

import pytest

from conftest import login, make_student

try:
    import numpy as np
    import onnx
    from onnx import TensorProto, helper
    HAVE_ONNX = True
except ImportError:   # pragma: no cover
    HAVE_ONNX = False


def wait_for(fn, timeout=30, step=0.3):
    end = time.time() + timeout
    while time.time() < end:
        v = fn()
        if v:
            return v
        time.sleep(step)
    return fn()


def fake_model(path, rows, size=64):
    """A tiny ONNX "detector" that always answers `rows` (end-to-end layout: x1 y1 x2 y2 score class)."""
    out = np.array([rows], dtype=np.float32)
    const = helper.make_tensor('dets', TensorProto.FLOAT, out.shape, out.flatten().tolist())
    nodes = [helper.make_node('Constant', [], ['c'], value=const),
             helper.make_node('ReduceSum', ['images'], ['s'], keepdims=0),
             helper.make_node('Mul', ['s', 'zero'], ['z']),
             helper.make_node('Add', ['c', 'z'], ['output0'])]
    graph = helper.make_graph(nodes, 'fake', [helper.make_tensor_value_info('images', TensorProto.FLOAT, [1, 3, size, size])],
                              [helper.make_tensor_value_info('output0', TensorProto.FLOAT, list(out.shape))],
                              [helper.make_tensor('zero', TensorProto.FLOAT, [], [0.0])])
    m = helper.make_model(graph, opset_imports=[helper.make_opsetid('', 13)])
    m.ir_version = 8
    onnx.save(m, path)
    return path


def upload(c, path, name):
    data = open(path, 'rb').read()
    r = c.post('/ai/models/upload', data={'upload_id': 'abcdef123456', 'offset': '0', 'last': '1', 'name': name},
               files={'chunk': ('chunk', data)})
    return r.get_json()


# ── permissions ──────────────────────────────────────────────────────────────
def test_default_permissions_match_the_old_rules(server):
    p = server.client()
    login(p, 'provost_male', 'provost@2024')
    assert p.get('/students/').status_code == 200
    assert p.get('/students/add').status_code == 302          # view only
    assert p.get('/cameras/setup').status_code == 302
    cook = server.client()
    login(cook, 'cook_male', 'cook@2024')
    assert cook.get('/kitchen/').status_code == 200
    assert cook.get('/meals/').status_code == 302
    page = cook.get('/kitchen/').text
    assert 'Kitchen &amp; Menu' in page or 'Kitchen & Menu' in page
    assert 'Movement Logs' not in page
    admin = server.client()
    login(admin, 'male_admin1', 'male@2024')
    assert admin.get('/cameras/').status_code == 200 and admin.get('/cameras/live').status_code == 200
    assert admin.get('/cameras/setup').status_code == 302      # adding cameras is the super admin's by default
    assert admin.get('/admin/permissions').status_code == 302


def test_superadmin_changes_a_role_and_a_single_user(server):
    sa = server.superadmin()
    assert sa.get('/admin/permissions').status_code == 200
    r = sa.post('/admin/permissions/role', json={'role': 'provost', 'levels': {'students': 2}}).get_json()
    assert r['ok'] and next(x for x in r['roles'] if x['key'] == 'provost')['levels']['students'] == 2
    p = server.client()
    login(p, 'provost_male', 'provost@2024')
    assert p.get('/students/add').status_code == 200
    r = p.post('/students/add', data={'student_id': '2299000001', 'full_name': 'Added By Provost', 'room_no': '7'})
    assert r.status_code == 302
    assert server.sql("SELECT hall FROM student_profiles WHERE student_id = '2299000001'")[0]['hall'] == 'male'
    sa.post('/admin/permissions/role/reset', json={'role': 'provost'})
    assert p.get('/students/add').status_code == 302

    cook_id = server.sql("SELECT id FROM users WHERE username = 'cook_male'")[0]['id']
    assert sa.post(f'/admin/permissions/user/{cook_id}', json={'levels': {'meals': 1}}).get_json()['ok']
    cook = server.client()
    login(cook, 'cook_male', 'cook@2024')
    assert cook.get('/meals/').status_code == 200
    assert cook.post('/meals/report/mark', data={}).status_code in (302, 403)   # view, not edit
    info = sa.get(f'/admin/permissions/user/{cook_id}').get_json()
    assert info['modules']['meals'] == {'role': 0, 'override': 1, 'effective': 1}


def test_custom_role_security_guard(server):
    sa = server.superadmin()
    r = sa.post('/admin/permissions/roles', json={'label': 'Security Guard', 'icon': 'fa-shield-halved', 'hall_bound': True}).get_json()
    assert r['ok'] and r['key'] == 'security_guard'
    sa.post('/admin/permissions/role', json={'role': 'security_guard', 'levels': {'gate_console': 2, 'movement': 1}})
    r = sa.post('/staff/add', data={'username': 'guard1', 'full_name': 'Gate Guard', 'role': 'security_guard', 'hall': 'male',
                                    'password': 'guard-pass-1'})
    assert r.status_code == 302
    g = server.client()
    login(g, 'guard1', 'guard-pass-1')
    home = g.get('/', follow_redirects=True)
    assert home.status_code == 200 and '/gate/male' in home.url
    assert g.get('/gate/inside').status_code == 200
    assert g.get('/gate/female').status_code == 403            # own hall only
    assert g.get('/students/').status_code == 302
    page = g.get('/gate/male').text
    assert 'Male Hall Gate' in page and 'Students' not in page.split('side-nav')[1].split('</nav>')[0]
    # a role in use cannot be deleted
    assert not sa.post('/admin/permissions/roles/security_guard/delete').get_json()['ok']


# ── cameras anywhere ─────────────────────────────────────────────────────────
def test_superadmin_adds_moves_and_removes_cameras(server):
    sa = server.superadmin()
    assert sa.get('/cameras/setup').status_code == 200
    r = sa.post('/cameras/setup/save', json={'hall': 'female', 'purpose': 'monitor', 'location': 'Reading room',
                                             'url': 'rtsp://u:p@10.0.0.9/stream1', 'enabled': False}).get_json()
    assert r['ok'] and r['created']
    cam = r['camera']
    assert cam['label'] == 'Reading room 1' and cam['purpose'] == 'monitor' and cam['slot'].startswith('cam_')
    cfg = sa.get('/cameras/api/config').get_json()
    assert cfg['female'][cam['slot']]['location'] == 'Reading room'
    r = sa.post('/cameras/setup/save', json={'hall': 'male', 'purpose': 'gate_in', 'location': 'Back gate'}).get_json()
    back = r['camera']
    assert back['purpose'] == 'gate_in' and not back['has_url'] and not back['enabled']
    # the gate console keeps showing the main gate and lists the back gate
    page = sa.get('/gate/male').text
    assert 'Back gate' in page and 'Other gate cameras' in page
    # removing a starter camera: it does not come back
    d4 = server.sql("SELECT id FROM camera_configs WHERE hall = 'male' AND slot = 'dining_4'")[0]['id']
    assert sa.post(f'/cameras/setup/{d4}/delete').get_json()['ok']
    assert not server.sql("SELECT id FROM camera_configs WHERE hall = 'male' AND slot = 'dining_4'")
    # dining routes accept only dining cameras
    assert sa.get('/cameras/dining/male/dining_4/status').status_code == 404
    assert sa.get(f"/cameras/dining/male/{back['slot']}/status").status_code == 404
    # an admin without "camera setup" cannot add cameras
    admin = server.client()
    login(admin, 'male_admin1', 'male@2024')
    assert admin.post('/cameras/setup/save', json={'hall': 'male', 'purpose': 'monitor'}).status_code == 403


def test_camera_wall_snapshot(server):
    sa = server.superadmin()
    cid = server.sql("SELECT id FROM camera_configs WHERE hall = 'male' AND slot = 'gate_in'")[0]['id']
    assert sa.get('/cameras/live').status_code == 200
    r = sa.get(f'/cameras/c/{cid}/snap.jpg')
    assert r.status_code == 200 and r.mimetype == 'image/jpeg' and r.data[:2] == b'\xff\xd8'
    st = sa.get('/cameras/live/status').get_json()
    assert st[str(cid)]['state'] == 'stopped'


# ── AI models ────────────────────────────────────────────────────────────────
@pytest.mark.skipif(not HAVE_ONNX, reason='needs the onnx Python package')
def test_model_upload_test_assign_and_events(server, tmp_path):
    sa = server.superadmin()
    path = fake_model(str(tmp_path / 'eat.onnx'), [[8, 8, 40, 40, 0.91, 0], [10, 10, 30, 50, 0.30, 1]])
    up = upload(sa, path, 'Eating detector.onnx')
    assert up['ok'] and up['done'] and up['file'] == 'Eating_detector.onnx' and up['peek']['ok']
    r = sa.post('/ai/models/add', json={'file': up['file'], 'name': 'Eating detector', 'task': 'detect',
                                        'labels': "names: ['eating', 'phone']", 'threshold': 0.5}).get_json()
    assert r['ok'], r
    mid = r['model']['id']
    assert r['model']['labels'] == ['eating', 'phone'] and r['model']['backend'] == 'cpu'
    lib = sa.get('/ai/models/api').get_json()['models']
    assert any(m['builtin'] and m['task'] == 'face' for m in lib) and any(m['id'] == mid for m in lib)

    # test on a picture
    import cv2
    img = np.full((240, 320, 3), 128, np.uint8)
    ok, png = cv2.imencode('.png', img)
    t = sa.post(f'/ai/models/{mid}/test', data={'threshold': '0.5'}, files={'image': ('t.png', png.tobytes())}).get_json()
    assert t['ok'] and [d['label'] for d in t['detections']] == ['eating'] and t['image'].startswith('data:image/jpeg;base64,')

    # run it on a camera without face recognition, watching "eating" → an event with a snapshot (+ hall alert)
    r = sa.post('/cameras/setup/save', json={'hall': 'male', 'purpose': 'dining', 'location': 'Dining hall', 'label': 'AI cam',
                                             'url': 'rtsp://u:p@10.0.0.10/s', 'enabled': False, 'face_on': False,
                                             'models': [{'model_id': mid, 'enabled': True, 'watch_labels': 'eating', 'interval_ms': 200,
                                                         'min_hits': 2, 'cooldown_s': 3600, 'alert': True}]}).get_json()
    cam = r['camera']
    assert cam['models'][0]['watch_labels'] == 'eating'
    src = tmp_path / 'frame.png'
    cv2.imwrite(str(src), np.full((360, 640, 3), 90, np.uint8))
    assert server.client().post('/__test__/camera-source', json={'script': [{'image': str(src), 'repeat': 400}]}).get_json()['ok']
    assert sa.post(f"/cameras/c/{cam['id']}/start").get_json()['ok']
    ev = wait_for(lambda: server.sql('SELECT * FROM ai_events'), timeout=40)
    assert ev and ev[0]['label'] == 'eating' and ev[0]['count'] == 1 and ev[0]['snapshot']
    st = sa.get('/cameras/live/status').get_json()[str(cam['id'])]
    assert st['face'] is False and st['models'][0]['counts'] == {'eating': 1}
    time.sleep(1.5)
    assert len(server.sql('SELECT * FROM ai_events')) == 1      # cooldown: one event per class
    alert = server.sql("SELECT * FROM alerts WHERE kind = 'ai'")
    assert alert and 'eating' in alert[0]['title']
    sa.post(f"/cameras/c/{cam['id']}/stop")

    # the events page, snapshot, review, export
    assert 'Eating detector' in sa.get('/ai/events').text
    eid = ev[0]['id']
    snap = sa.get(f'/ai/events/{eid}/snap.jpg')
    assert snap.status_code == 200 and snap.data[:2] == b'\xff\xd8'
    assert sa.post('/ai/events/review', json={'ids': [eid]}).get_json()['reviewed'] == 1
    assert 'eating' in sa.get('/ai/events/export').text
    # provost: view events, cannot review
    p = server.client()
    login(p, 'provost_male', 'provost@2024')
    assert p.get('/ai/events').status_code == 200
    assert p.post('/ai/events/review', json={'all': True}).status_code == 403

    # deleting the model unassigns it
    assert sa.post(f'/ai/models/{mid}/delete').get_json()['ok']
    assert not server.sql('SELECT * FROM camera_models WHERE model_id = ?', mid)
    assert not os.path.exists(server.data / 'models' / 'Eating_detector.onnx')


@pytest.mark.skipif(not HAVE_ONNX, reason='needs the onnx Python package')
def test_classifier_and_bad_uploads(server, tmp_path):
    sa = server.superadmin()
    # whole-frame classifier: output [1, 3] scores
    out = np.array([[0.1, 0.7, 0.2]], dtype=np.float32)
    const = helper.make_tensor('p', TensorProto.FLOAT, out.shape, out.flatten().tolist())
    nodes = [helper.make_node('Constant', [], ['c'], value=const), helper.make_node('ReduceSum', ['images'], ['s'], keepdims=0),
             helper.make_node('Mul', ['s', 'zero'], ['z']), helper.make_node('Add', ['c', 'z'], ['output0'])]
    g = helper.make_graph(nodes, 'cls', [helper.make_tensor_value_info('images', TensorProto.FLOAT, [1, 3, 32, 32])],
                          [helper.make_tensor_value_info('output0', TensorProto.FLOAT, [1, 3])], [helper.make_tensor('zero', TensorProto.FLOAT, [], [0.0])])
    m = helper.make_model(g, opset_imports=[helper.make_opsetid('', 13)])
    m.ir_version = 8
    onnx.save(m, str(tmp_path / 'clean.onnx'))
    up = upload(sa, str(tmp_path / 'clean.onnx'), 'clean.onnx')
    r = sa.post('/ai/models/add', json={'file': up['file'], 'name': 'Dining clean?', 'task': 'classify', 'labels': 'clean\ndirty\nempty',
                                        'threshold': 0.5}).get_json()
    import cv2
    ok, png = cv2.imencode('.png', np.zeros((50, 50, 3), np.uint8))
    t = sa.post(f"/ai/models/{r['model']['id']}/test", files={'image': ('x.png', png.tobytes())}).get_json()
    assert t['ok'] and t['detections'][0]['label'] == 'dirty' and abs(t['detections'][0]['score'] - 0.7) < 1e-3
    # wrong file types, out-of-order chunks, missing file, admin without the permission
    assert sa.post('/ai/models/upload', data={'upload_id': 'abcdef123456', 'offset': '0', 'last': '1', 'name': 'x.exe'},
                   files={'chunk': ('chunk', b'MZ')}).status_code == 400
    assert sa.post('/ai/models/upload', data={'upload_id': 'abcdef999999', 'offset': '50', 'last': '1', 'name': 'x.onnx'},
                   files={'chunk': ('chunk', b'xx')}).status_code == 409
    assert sa.post('/ai/models/add', json={'file': '../../etc/passwd', 'name': 'x'}).status_code == 400
    admin = server.client()
    login(admin, 'male_admin1', 'male@2024')
    assert admin.get('/ai/models').status_code == 302
    assert admin.post('/ai/models/add', json={'file': up['file'], 'name': 'y'}).status_code == 403


# ── activity log ─────────────────────────────────────────────────────────────
def test_activity_log_records_changes_and_failed_sign_ins(server):
    bad = server.client()
    login(bad, 'superadmin', 'wrong-password')
    sa = server.superadmin()
    make_student(server, '2299000002', 'Logged Student')
    rows = server.sql('SELECT endpoint, username, status FROM audit_log ORDER BY id')
    eps = [r['endpoint'] for r in rows]
    assert 'auth.login_failed' in eps and 'auth.login' in eps and 'students.add' in eps
    page = sa.get('/admin/activity').text
    assert 'Added a student' in page and 'Failed sign-in' in page
    admin = server.client()
    login(admin, 'male_admin1', 'male@2024')
    assert admin.get('/admin/activity').status_code == 302
