"""Sign-up (only residents already on the hall's list) and forgot-password with a one-time code (OTP)."""
import os
import re

from conftest import login, make_student

REG = {'hall': 'male', 'student_id': '2154901129', 'room_no': '207', 'phone': '01711-223344', 'email': 'masum@example.com',
       'password': 'mypass123', 'confirm_password': 'mypass123'}


def register(c, **over):
    return c.post('/register', data=dict(REG, **over), follow_redirects=True)


def outbox(server):
    p = os.path.join(str(server.data.parent), 'instance', 'outbox.log')
    return open(p).read() if os.path.exists(p) else ''


def last_code(server):
    return re.findall(r'reset code: (\d{6})', outbox(server))[-1]


def test_login_page_links(server):
    r = server.client().get('/login')
    assert r.status_code == 200 and '/forgot-password' in r.text and '/register' in r.text
    for path in ('/register', '/forgot-password'):
        assert server.client().get(path).status_code == 200


def test_only_listed_residents_can_register(server):
    c = server.client()
    assert 'not in this hall' in register(c).text                       # the office has not added this ID yet
    make_student(server, sid='2154901129', room='207')
    server.exec("UPDATE users SET last_login = NULL WHERE username = '2154901129'")
    assert 'not in this hall' in register(c, hall='female').text          # wrong hall
    assert 'do not match' in register(c, room_no='999').text              # wrong room
    assert 'do not match' in register(c, confirm_password='other123').text
    r = register(c)
    assert 'You are registered' in r.text
    u = server.sql("SELECT phone, email, must_change_password FROM users WHERE username = '2154901129'")[0]
    assert u['phone'] == '01711-223344' and u['email'] == 'masum@example.com' and u['must_change_password'] == 0
    assert 'Plan your meals' in login(server.client(), '2154901129', 'mypass123').text
    assert 'already registered' in register(c, password='another1', confirm_password='another1').text


def test_signed_in_resident_counts_as_registered(server):
    make_student(server, sid='2154901129')
    login(server.client(), '2154901129', '2154901129')                    # used the office's initial password already
    assert 'already registered' in register(server.client()).text


def test_forgot_password_with_email_code(server):
    make_student(server, sid='2154901129', room='207')
    server.exec("UPDATE users SET last_login = NULL WHERE username = '2154901129'")
    register(server.client())
    c = server.client()
    r = c.post('/forgot-password', data={'username': '2154901129', 'channel': 'email'})
    assert 'Enter the code' in r.text and 'm***' in r.text
    assert 'masum@example.com' in outbox(server)
    token = re.search(r'name="token" value="([^"]+)"', r.text).group(1)
    code = last_code(server)
    bad = c.post('/forgot-password/verify', data={'token': token, 'code': '000000' if code != '000000' else '111111',
                                                  'password': 'newpass1', 'confirm_password': 'newpass1'})
    assert 'Wrong code' in bad.text
    ok = c.post('/forgot-password/verify', data={'token': token, 'code': code, 'password': 'newpass1', 'confirm_password': 'newpass1'})
    assert 'Password changed' in ok.text
    assert 'Invalid username' in login(server.client(), '2154901129', 'mypass123').text
    assert 'Plan your meals' in login(server.client(), '2154901129', 'newpass1').text
    again = c.post('/forgot-password/verify', data={'token': token, 'code': code, 'password': 'x123456', 'confirm_password': 'x123456'})
    assert 'has ended' in again.text                                       # a code works once


def test_forgot_password_sms_and_limits(server):
    make_student(server, sid='2154901129', room='207')
    server.exec("UPDATE users SET last_login = NULL WHERE username = '2154901129'")
    register(server.client())
    c = server.client()
    r = c.post('/forgot-password', data={'username': '2154901129', 'channel': 'sms'})
    assert 'Enter the code' in r.text and 'sms 01711-223344' in outbox(server)
    assert 'wait a minute' in c.post('/forgot-password', data={'username': '2154901129', 'channel': 'sms'}).text
    token = re.search(r'name="token" value="([^"]+)"', r.text).group(1)
    for _ in range(5):
        c.post('/forgot-password/verify', data={'token': token, 'code': '999999', 'password': 'newpass1', 'confirm_password': 'newpass1'})
    r = c.post('/forgot-password/verify', data={'token': token, 'code': last_code(server), 'password': 'newpass1', 'confirm_password': 'newpass1'})
    assert 'Too many wrong codes' in r.text


def test_forgot_password_only_for_registered(server):
    make_student(server, sid='2154901129')
    server.exec("UPDATE users SET last_login = NULL WHERE username = '2154901129'")
    c = server.client()
    assert 'not registered yet' in c.post('/forgot-password', data={'username': '2154901129', 'channel': 'email'}).text
    assert 'No registered account' in c.post('/forgot-password', data={'username': 'nobody', 'channel': 'email'}).text
    assert 'No registered account' in c.post('/forgot-password', data={'username': 'superadmin', 'channel': 'email'}).text
    assert 'reset code' not in outbox(server)


def test_public_forms_need_csrf(csrf_server):
    c = csrf_server.client()
    assert c.post('/register', data=REG).status_code == 400
    assert 'name="csrf_token"' in c.get('/register').text
