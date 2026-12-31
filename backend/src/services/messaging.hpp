// One-time codes and other short messages to a person's e-mail or mobile. Sent with the `curl` program (in the image):
//   e-mail: SMTP_URL (smtps://smtp.gmail.com:465), SMTP_USER, SMTP_PASSWORD, SMTP_FROM
//   SMS:    SMS_API_URL — an HTTP GET template of the SMS gateway with {to} and {text}, e.g.
//           http://bulksmsbd.net/api/smsapi?api_key=KEY&type=text&senderid=ID&number={to}&message={text}
// With SMARTHALL_TESTING=1 nothing is sent: messages are appended to <instance>/outbox.log.
#pragma once
#include <string>

namespace messaging {

bool email_enabled();
bool sms_enabled();
bool send_email(const std::string& to, const std::string& subject, const std::string& body);
bool send_sms(const std::string& to, const std::string& text);

}  // namespace messaging
