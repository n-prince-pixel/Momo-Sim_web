#include "httplib.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <map>
#include <vector>
#include <string>
#include <stdexcept>
#include <ctime>
#include <cstdio>
#include <mutex>
#include <functional>
#include <random>
using namespace std;

class MomoError : public runtime_error {
public:
    using runtime_error::runtime_error;
};

struct Transaction {
    string type, other, time;
    double amount, fee;
};

class Account {
    string phone, name, pin;
    double balance = 0;
    int failed = 0;
    bool locked = false;
    vector<Transaction> history;

    void record(const string& type, const string& other, double amt, double fee) {
        time_t t = time(nullptr);
        string ts = ctime(&t);
        ts.pop_back();
        history.push_back({type, other, ts, amt, fee});
    }

public:
    Account() {}
    Account(string p, string n, string pn) : phone(p), name(n), pin(pn) {}

    const string& getPhone() const { return phone; }
    const string& getName() const { return name; }
    const string& getPin() const { return pin; }
    double getBalance() const { return balance; }
    int getFailed() const { return failed; }
    bool isLocked() const { return locked; }
    const vector<Transaction>& getHistory() const { return history; }

    void restore(double bal, int f, bool l) { balance = bal; failed = f; locked = l; }
    void addHistory(const Transaction& t) { history.push_back(t); }
    void unlock() { locked = false; failed = 0; }  void lock() { locked = true; }  void setPin(const string& p) { pin = p; failed = 0; }

    void checkPin(const string& attempt) {
        if (locked) throw MomoError("Account is locked");
        if (attempt != pin) {
            if (++failed >= 3) locked = true;
            throw MomoError(locked ? "Wrong PIN. Account locked" : "Wrong PIN");
        }
        failed = 0;
    }
    void credit(double amt, const string& type, const string& other) {
        balance += amt;
        record(type, other, amt, 0);
    }
    void debit(double amt, const string& type, const string& other, double fee = 0) {
        if (amt + fee > balance) throw MomoError("Insufficient funds");
        balance -= amt + fee;
        record(type, other, amt, fee);
    }
};

class Bank {
    map<string, Account> accounts;

public:
    bool empty() const { return accounts.empty(); }
    const map<string, Account>& all() const { return accounts; }

    void createAccount(const string& phone, const string& name, const string& pin) {
        auto bad = [](const string& s) { return s.find('|') != string::npos; };
        if (phone.empty() || name.empty()) throw MomoError("Phone and name required");
        if (bad(phone) || bad(name) || bad(pin)) throw MomoError("Character | is not allowed");
        if (accounts.count(phone)) throw MomoError("Phone already registered");
        if (pin.size() != 4) throw MomoError("PIN must be 4 characters");
        accounts[phone] = Account(phone, name, pin);
    }
    Account& login(const string& phone, const string& pin) {
        auto it = accounts.find(phone);
        if (it == accounts.end()) throw MomoError("Account not found");
        it->second.checkPin(pin);
        return it->second;
    }
    Account* find(const string& phone) {
        auto it = accounts.find(phone);
        return it == accounts.end() ? nullptr : &it->second;
    }
    double transferFee(double amt) { return amt > 1000 ? amt * 0.01 : 0; }

    void deposit(Account& a, double amt) {
        if (amt <= 0) throw MomoError("Invalid amount");
        a.credit(amt, "DEPOSIT", "-");
    }
    void withdraw(Account& a, double amt) {
        if (amt <= 0) throw MomoError("Invalid amount");
        a.debit(amt, "WITHDRAW", "-");
    }
    void transfer(Account& from, const string& toPhone, double amt) {
        if (amt <= 0) throw MomoError("Invalid amount");
        auto it = accounts.find(toPhone);
        if (it == accounts.end()) throw MomoError("Receiver not found");
        if (toPhone == from.getPhone()) throw MomoError("Cannot send to yourself");
        from.debit(amt, "SENT", toPhone, transferFee(amt));
        it->second.credit(amt, "RECEIVED", from.getPhone());
    }

    void save(const string& file) {
        string tmp = file + ".tmp";
        ofstream out(tmp);
        if (!out) throw MomoError("Cannot save data");
        out.precision(15);
        for (auto& entry : accounts) {
            Account& a = entry.second;
            out << "A|" << a.getPhone() << "|" << a.getName() << "|" << a.getPin() << "|"
                << a.getBalance() << "|" << a.getFailed() << "|" << (a.isLocked() ? 1 : 0) << "\n";
            for (auto& t : a.getHistory())
                out << "T|" << a.getPhone() << "|" << t.type << "|" << t.other << "|"
                    << t.time << "|" << t.amount << "|" << t.fee << "\n";
        }
        out.close();
        rename(tmp.c_str(), file.c_str());
    }

    void load(const string& file) {
        ifstream in(file);
        if (!in) return;
        string line;
        while (getline(in, line)) {
            vector<string> f;
            stringstream ss(line);
            string part;
            while (getline(ss, part, '|')) f.push_back(part);
            try {
                if (f.size() == 7 && f[0] == "A") {
                    Account a(f[1], f[2], f[3]);
                    a.restore(stod(f[4]), stoi(f[5]), f[6] == "1");
                    accounts[f[1]] = a;
                } else if (f.size() == 7 && f[0] == "T") {
                    auto it = accounts.find(f[1]);
                    if (it != accounts.end())
                        it->second.addHistory({f[2], f[3], f[4], stod(f[5]), stod(f[6])});
                }
            } catch (...) {}
        }
    }
};

// ---------- Web UI ----------
#include <iomanip>

const string DATA_FILE = "momo_data.txt";

mutex mtx;
Bank bank;
map<string, string> sessions;                  // token -> phone
map<string, pair<string, bool>> flashes;       // token -> (message, isError)

void autosave() {
    try { bank.save(DATA_FILE); }
    catch (const exception& e) { cout << "Warning: " << e.what() << "\n"; }
}

string esc(const string& s) {
    string r;
    for (char c : s) {
        if (c == '<') r += "&lt;";
        else if (c == '>') r += "&gt;";
        else if (c == '&') r += "&amp;";
        else if (c == '"') r += "&quot;";
        else if (c == '\'') r += "&#39;";
        else r += c;
    }
    return r;
}

string money(double v) {
    ostringstream o;
    o << fixed << setprecision(2) << v;
    string s = o.str();
    size_t dot = s.find('.');
    string ip = s.substr(0, dot), dec = s.substr(dot);
    if (dec == ".00") dec = "";
    string out;
    int cnt = 0;
    for (int i = (int)ip.size() - 1; i >= 0; i--) {
        out.insert(out.begin(), ip[i]);
        if (++cnt % 3 == 0 && i > 0 && ip[i - 1] != '-') out.insert(out.begin(), ' ');
    }
    return out + dec;
}

double toAmount(const string& s) {
    try { return stod(s); }
    catch (...) { throw MomoError("Invalid amount"); }
}

static const string CSS = R"CSS(
*{box-sizing:border-box;margin:0;padding:0;-webkit-tap-highlight-color:transparent}
body{font-family:-apple-system,Segoe UI,Roboto,sans-serif;background:#f2f3f7;color:#1c1c28}
.app{max-width:480px;margin:auto;min-height:100vh;padding-bottom:90px}
.top{background:#ffcc00;padding:22px 18px 70px;border-radius:0 0 28px 28px}
.top h1{font-size:20px}
.top p{font-size:13px;opacity:.75;margin-top:2px}
.card{background:#fff;border-radius:18px;padding:16px;margin:0 16px 14px;box-shadow:0 4px 14px rgba(0,0,0,.07)}
.bal{margin-top:-52px}
.bal small{color:#777;font-size:13px}
.amt{font-size:30px;font-weight:800;margin-top:4px;display:flex;justify-content:space-between;align-items:center}
.eye{background:none;border:0;font-size:20px;cursor:pointer}
.grid{display:grid;grid-template-columns:repeat(4,1fr);gap:8px;text-align:center}
.grid a{text-decoration:none;color:#1c1c28;font-size:12px;font-weight:600}
.ico{width:52px;height:52px;margin:0 auto 6px;border-radius:16px;background:#fff6cc;display:flex;align-items:center;justify-content:center;font-size:24px}
h3{font-size:16px;margin:4px 16px 10px}
.tx{display:flex;align-items:center;gap:12px;padding:10px 0;border-bottom:1px solid #f0f0f0}
.tx:last-child{border:0}
.tx .ico{width:42px;height:42px;margin:0;font-size:18px;border-radius:50%}
.info{flex:1}
.info b{display:block;font-size:14px}
.info span{font-size:12px;color:#888}
.amt2{text-align:right;font-size:14px}
.amt2 small{display:block;color:#999;font-weight:400;font-size:11px}
.pos{color:#0a8f4d;font-weight:700}
.neg{color:#d7263d;font-weight:700}
.bar{display:flex;align-items:center;gap:12px;background:#ffcc00;padding:16px 18px;border-radius:0 0 22px 22px;margin-bottom:16px}
.bar a{font-size:22px;text-decoration:none;color:#1c1c28}
.bar h2{font-size:18px}
label{display:block;font-size:13px;color:#555;margin:10px 0 4px}
input{width:100%;padding:13px;border:1.5px solid #e2e2e8;border-radius:12px;font-size:16px;background:#fafafa}
input:focus{outline:none;border-color:#ffcc00;background:#fff}
.btn{display:block;width:100%;margin-top:16px;padding:14px;border:0;border-radius:12px;background:#ffcc00;color:#1c1c28;font-size:16px;font-weight:700;text-align:center;text-decoration:none;cursor:pointer}
.btn.dark{background:#1c1c28;color:#fff}
.btn.red{background:#fde8ea;color:#d7263d}
.note{font-size:12px;color:#888;margin-top:10px}
.flash{position:fixed;top:12px;left:16px;right:16px;max-width:448px;margin:auto;z-index:20;padding:13px 14px;border-radius:12px;font-size:14px;font-weight:600;box-shadow:0 4px 14px rgba(0,0,0,.15)}
.flash.ok{background:#e3f6ec;color:#0a8f4d}
.flash.err{background:#fde8ea;color:#d7263d}
.nav{position:fixed;bottom:0;left:0;right:0;max-width:480px;margin:auto;background:#fff;display:flex;border-top:1px solid #eee;padding:8px 0 10px}
.nav a{flex:1;text-align:center;text-decoration:none;color:#999;font-size:11px;font-weight:600}
.nav a span{display:block;font-size:20px}
.nav a.on{color:#1c1c28}
.login{padding:50px 22px 20px}
.logo{width:72px;height:72px;border-radius:22px;background:#ffcc00;display:flex;align-items:center;justify-content:center;font-size:34px;margin:0 auto 14px}
.center{text-align:center}
.avatar{width:80px;height:80px;border-radius:50%;background:#ffcc00;display:flex;align-items:center;justify-content:center;font-size:34px;font-weight:800;margin:0 auto 10px}
.row{display:flex;justify-content:space-between;padding:12px 0;border-bottom:1px solid #f0f0f0;font-size:14px}
.row:last-child{border:0}
.row span{color:#888}
.empty{color:#888;font-size:14px;text-align:center;padding:10px 0}
)CSS";

string layout(const string& body, const string& active, const string& flash, bool bad) {
    ostringstream o;
    o << "<!DOCTYPE html><html><head><meta charset='utf-8'>"
         "<meta name='viewport' content='width=device-width, initial-scale=1'>"
         "<title>MoMo</title><style>" << CSS << "</style></head><body><div class='app'>";
    if (!flash.empty())
        o << "<div class='flash " << (bad ? "err" : "ok") << "'>" << esc(flash) << "</div>"
             "<script>setTimeout(function(){var f=document.querySelector('.flash');"
             "if(f)f.style.display='none';},4000);</script>";
    o << body << "</div>";
    if (!active.empty()) {
        struct Tab { const char *href, *ico, *label, *key; };
        Tab tabs[] = {{"/home", "🏠", "Home", "home"}, {"/send", "💸", "Send", "send"},
                      {"/history", "🧾", "History", "history"}, {"/profile", "👤", "Profile", "profile"}};
        o << "<div class='nav'>";
        for (auto& t : tabs)
            o << "<a href='" << t.href << "' class='" << (active == t.key ? "on" : "") << "'><span>"
              << t.ico << "</span>" << t.label << "</a>";
        o << "</div>";
    }
    o << "</body></html>";
    return o.str();
}

string txRow(const Transaction& t) {
    bool in = (t.type == "RECEIVED" || t.type == "DEPOSIT");
    string icon, title;
    if (t.type == "DEPOSIT") { icon = "💰"; title = "Deposit"; }
    else if (t.type == "WITHDRAW") { icon = "🏧"; title = "Withdrawal"; }
    else if (t.type == "SENT") { icon = "📤"; title = "Sent to " + t.other; }
    else { icon = "📥"; title = "Received from " + t.other; }
    string when = t.time.size() >= 16 ? t.time.substr(4, 12) : t.time;
    string fee = t.fee > 0 ? "Fee " + money(t.fee) : "";
    ostringstream o;
    o << "<div class='tx'><div class='ico'>" << icon << "</div><div class='info'><b>"
      << esc(title) << "</b><span>" << esc(when) << "</span></div><div class='amt2 "
      << (in ? "pos" : "neg") << "'>" << (in ? "+" : "-") << money(t.amount)
      << "<small>" << fee << "</small></div></div>";
    return o.str();
}

string subBar(const string& title) {
    return "<div class='bar'><a href='/home'>←</a><h2>" + title + "</h2></div>";
}

string homePage(Account& a) {
    ostringstream o;
    o << "<div class='top'><h1>Hello, " << esc(a.getName()) << " 👋</h1><p>"
      << esc(a.getPhone()) << "</p></div>"
      << "<div class='card bal'><small>Available balance</small><div class='amt'>"
         "<span id='b'>" << money(a.getBalance()) << " FCFA</span>"
         "<button class='eye' onclick='tg()'>👁</button></div></div>"
      << "<div class='card'><div class='grid'>"
         "<a href='/send'><div class='ico'>💸</div>Send</a>"
         "<a href='/deposit'><div class='ico'>💰</div>Deposit</a>"
         "<a href='/withdraw'><div class='ico'>🏧</div>Withdraw</a>"
         "<a href='/history'><div class='ico'>🧾</div>History</a></div></div>"
      << "<h3>Recent activity</h3><div class='card'>";
    auto& h = a.getHistory();
    if (h.empty()) o << "<div class='empty'>No transactions yet</div>";
    int shown = 0;
    for (int i = (int)h.size() - 1; i >= 0 && shown < 4; i--, shown++) o << txRow(h[i]);
    o << "</div>"
         "<script>function tg(){var b=document.getElementById('b');"
         "if(window.hid){b.textContent=window.hid;window.hid=null;}"
         "else{window.hid=b.textContent;b.textContent='•••• FCFA';}}</script>";
    return o.str();
}

string sendPage(Account&) {
    return subBar("Send money") +
           "<div class='card'><form method='post' action='/send'>"
           "<label>Receiver phone</label><input name='to' inputmode='numeric' placeholder='e.g. 677000002' required>"
           "<label>Amount (FCFA)</label><input name='amount' inputmode='decimal' placeholder='0' required>"
           "<label>Your PIN</label><input name='pin' type='password' maxlength='4' required>"
           "<button class='btn'>Send</button></form>"
           "<p class='note'>Fee: 1% on amounts above 1 000 FCFA.</p></div>";
}

string depositPage(Account&) {
    return subBar("Deposit") +
           "<div class='card'><form method='post' action='/deposit'>"
           "<label>Amount (FCFA)</label><input name='amount' inputmode='decimal' placeholder='0' required>"
           "<button class='btn'>Deposit</button></form>"
           "<p class='note'>Simulation of a cash deposit at an agent.</p></div>";
}

string withdrawPage(Account&) {
    return subBar("Withdraw") +
           "<div class='card'><form method='post' action='/withdraw'>"
           "<label>Amount (FCFA)</label><input name='amount' inputmode='decimal' placeholder='0' required>"
           "<label>Your PIN</label><input name='pin' type='password' maxlength='4' required>"
           "<button class='btn'>Withdraw</button></form></div>";
}

string historyPage(Account& a) {
    ostringstream o;
    o << subBar("History") << "<div class='card'>";
    auto& h = a.getHistory();
    if (h.empty()) o << "<div class='empty'>No transactions yet</div>";
    int shown = 0;
    for (int i = (int)h.size() - 1; i >= 0 && shown < 50; i--, shown++) o << txRow(h[i]);
    o << "</div>";
    return o.str();
}

string profilePage(Account& a) {
    string ini = a.getName().empty() ? "?" : a.getName().substr(0, 1);
    if ((unsigned char)ini[0] < 128) ini[0] = toupper(ini[0]);
    ostringstream o;
    o << subBar("Profile")
      << "<div class='card'><div class='center'><div class='avatar'>" << esc(ini) << "</div><b>"
      << esc(a.getName()) << "</b></div></div>"
      << "<div class='card'>"
         "<div class='row'><span>Phone</span><b>" << esc(a.getPhone()) << "</b></div>"
         "<div class='row'><span>Balance</span><b>" << money(a.getBalance()) << " FCFA</b></div>"
         "<div class='row'><span>Status</span><b>" << (a.isLocked() ? "Locked" : "Active") << "</b></div>"
         "<div class='row'><span>Transactions</span><b>" << a.getHistory().size() << "</b></div></div>"
      << "<div class='card'><a class='btn red' style='margin-top:0' href='/logout'>Logout</a></div>";
    return o.str();
}

string loginPage(const string& msg = "", bool bad = false) {
    string body =
        "<div class='login'><div class='center'><div class='logo'>📱</div><h2>MoMo</h2>"
        "<p class='note'>Send and receive money</p></div>"
        "<div class='card' style='margin:20px 0'><form method='post' action='/login'>"
        "<label>Phone number</label><input name='phone' inputmode='numeric' placeholder='Phone' required>"
        "<label>PIN</label><input name='pin' type='password' maxlength='4' required>"
        "<button class='btn'>Login</button></form></div>"
        "<p class='center note'>New here? <a href='/register'>Create an account</a></p></div>";
    return layout(body, "", msg, bad);
}

string registerPage(const string& msg = "", bool bad = false) {
    string body =
        "<div class='login'><div class='center'><div class='logo'>📱</div><h2>Create account</h2></div>"
        "<div class='card' style='margin:20px 0'><form method='post' action='/register'>"
        "<label>Phone number</label><input name='phone' inputmode='numeric' placeholder='Phone' required>"
        "<label>Full name</label><input name='name' placeholder='Name' required>"
        "<label>PIN (4 characters)</label><input name='pin' type='password' maxlength='4' required>"
        "<button class='btn'>Create account</button></form></div>"
        "<p class='center note'>Already have an account? <a href='/'>Login</a></p></div>";
    return layout(body, "", msg, bad);
}

string getToken(const httplib::Request& req) {
    string c = req.get_header_value("Cookie");
    size_t p = c.find("token=");
    if (p == string::npos) return "";
    size_t e = c.find(';', p);
    return c.substr(p + 6, e == string::npos ? string::npos : e - p - 6);
}

Account* current(const httplib::Request& req) {
    auto it = sessions.find(getToken(req));
    if (it == sessions.end()) return nullptr;
    Account* acc = bank.find(it->second); return (acc && !acc->isLocked()) ? acc : nullptr;
}

Account* auth(const httplib::Request& req, httplib::Response& res) {
    Account* a = current(req);
    if (!a) res.set_redirect("/");
    return a;
}

string takeFlash(const httplib::Request& req, bool& bad) {
    bad = false;
    auto it = flashes.find(getToken(req));
    if (it == flashes.end()) return "";
    string m = it->second.first;
    bad = it->second.second;
    flashes.erase(it);
    return m;
}

void setFlash(const httplib::Request& req, const string& m, bool bad) {
    flashes[getToken(req)] = {m, bad};
}

// ---------- Admin ----------
#include <set>

const string ADMIN_PASSWORD = "MyNewPass";

set<string> adminSessions;
map<string, pair<string, bool>> adminFlashes;

static const string ADMIN_CSS = R"CSS(
.top.adm{background:#1c1c28;color:#fff}
.top.adm p{opacity:.7}
.stats{display:grid;grid-template-columns:1fr 1fr;gap:10px;margin:-52px 16px 14px}
.stat{background:#fff;border-radius:16px;padding:14px;box-shadow:0 4px 14px rgba(0,0,0,.07)}
.stat b{display:block;font-size:20px;margin-bottom:2px}
.stat span{font-size:12px;color:#888}
.user{display:flex;align-items:center;gap:12px;padding:10px 0;border-bottom:1px solid #f0f0f0;text-decoration:none;color:inherit}
.user:last-child{border:0}
.user .ico{width:42px;height:42px;margin:0;font-size:18px;border-radius:50%}
.badge{font-size:11px;padding:3px 9px;border-radius:20px;font-weight:700}
.badge.good{background:#e3f6ec;color:#0a8f4d}
.badge.bad{background:#fde8ea;color:#d7263d}
.alink{display:block;text-align:center;margin:6px 0 20px;font-size:13px}
)CSS";

string getAdminToken(const httplib::Request& req) {
    string c = req.get_header_value("Cookie");
    size_t p = c.find("adm=");
    if (p == string::npos) return "";
    size_t e = c.find(';', p);
    return c.substr(p + 4, e == string::npos ? string::npos : e - p - 4);
}

bool isAdmin(const httplib::Request& req) {
    string t = getAdminToken(req);
    return !t.empty() && adminSessions.count(t) > 0;
}

string takeAdminFlash(const httplib::Request& req, bool& bad) {
    bad = false;
    auto it = adminFlashes.find(getAdminToken(req));
    if (it == adminFlashes.end()) return "";
    string m = it->second.first;
    bad = it->second.second;
    adminFlashes.erase(it);
    return m;
}

void setAdminFlash(const httplib::Request& req, const string& m, bool bad) {
    adminFlashes[getAdminToken(req)] = {m, bad};
}

string adminLayout(const string& body, const string& flash, bool bad) {
    ostringstream o;
    o << "<!DOCTYPE html><html><head><meta charset='utf-8'>"
         "<meta name='viewport' content='width=device-width, initial-scale=1'>"
         "<title>MoMo Admin</title><style>" << CSS << ADMIN_CSS
      << "</style></head><body><div class='app'>";
    if (!flash.empty())
        o << "<div class='flash " << (bad ? "err" : "ok") << "'>" << esc(flash) << "</div>"
             "<script>setTimeout(function(){var f=document.querySelector('.flash');"
             "if(f)f.style.display='none';},4000);</script>";
    o << body << "</div></body></html>";
    return o.str();
}

string adminLoginPage(const string& msg = "", bool bad = false) {
    string body =
        "<div class='login'><div class='center'><div class='logo'>🛡️</div><h2>Admin</h2>"
        "<p class='note'>Restricted area</p></div>"
        "<div class='card' style='margin:20px 0'><form method='post' action='/admin/login'>"
        "<label>Admin password</label><input name='password' type='password' required>"
        "<button class='btn dark'>Enter</button></form></div>"
        "<p class='center note'><a href='/'>Back to the app</a></p></div>";
    return adminLayout(body, msg, bad);
}

string adminDashboard() {
    int users = 0, locked = 0;
    long txs = 0;
    double total = 0, fees = 0;
    for (auto& e : bank.all()) {
        const Account& a = e.second;
        users++;
        if (a.isLocked()) locked++;
        total += a.getBalance();
        for (auto& t : a.getHistory()) {
            if (t.type != "RECEIVED") txs++;
            fees += t.fee;
        }
    }
    ostringstream o;
    o << "<div class='top adm'><h1>Admin dashboard 🛡️</h1><p>Manage users and accounts</p></div>"
      << "<div class='stats'>"
      << "<div class='stat'><b>" << users << "</b><span>Users</span></div>"
      << "<div class='stat'><b>" << (users - locked) << "</b><span>Active accounts</span></div>"
      << "<div class='stat'><b>" << locked << "</b><span>Locked accounts</span></div>"
      << "<div class='stat'><b>" << txs << "</b><span>Transactions</span></div>"
      << "<div class='stat'><b>" << money(total) << "</b><span>Total balance (FCFA)</span></div>"
      << "<div class='stat'><b>" << money(fees) << "</b><span>Fees collected (FCFA)</span></div>"
      << "</div><h3>Users</h3><div class='card'>";
    for (auto& e : bank.all()) {
        const Account& a = e.second;
        o << "<a class='user' href='/admin/user?phone=" << esc(a.getPhone()) << "'>"
          << "<div class='ico'>👤</div><div class='info'><b>" << esc(a.getName())
          << "</b><span>" << esc(a.getPhone()) << "</span></div><div class='amt2'><b>"
          << money(a.getBalance()) << "</b><small><span class='badge "
          << (a.isLocked() ? "bad'>Locked" : "good'>Active") << "</span></small></div></a>";
    }
    o << "</div><a class='alink' href='/admin/logout'>Admin logout</a>";
    return o.str();
}

string adminUserPage(Account& a) {
    string ini = a.getName().empty() ? "?" : a.getName().substr(0, 1);
    if ((unsigned char)ini[0] < 128) ini[0] = toupper(ini[0]);
    string ph = esc(a.getPhone());
    string hidden = "<input type='hidden' name='phone' value='" + ph + "'>";
    ostringstream o;
    o << "<div class='bar'><a href='/admin/dashboard'>←</a><h2>User details</h2></div>"
      << "<div class='card'><div class='center'><div class='avatar'>" << esc(ini)
      << "</div><b>" << esc(a.getName()) << "</b></div></div>"
      << "<div class='card'>"
         "<div class='row'><span>Phone</span><b>" << ph << "</b></div>"
         "<div class='row'><span>Balance</span><b>" << money(a.getBalance()) << " FCFA</b></div>"
         "<div class='row'><span>Status</span><b>" << (a.isLocked() ? "Locked" : "Active") << "</b></div>"
         "<div class='row'><span>Failed PIN tries</span><b>" << a.getFailed() << "</b></div></div>"
      << "<div class='card'><form method='post' action='/admin/toggle'>" << hidden
      << "<button class='btn dark' style='margin-top:0'>"
      << (a.isLocked() ? "Unlock account" : "Lock account") << "</button></form></div>"
      << "<div class='card'><form method='post' action='/admin/resetpin'>" << hidden
      << "<label>New PIN (4 characters)</label>"
         "<input name='pin' type='password' maxlength='4' required>"
         "<button class='btn'>Reset PIN</button></form></div>"
      << "<div class='card'><form method='post' action='/admin/credit'>" << hidden
      << "<label>Add money (FCFA)</label>"
         "<input name='amount' inputmode='decimal' placeholder='0' required>"
         "<button class='btn'>Add money</button></form>"
         "<p class='note'>Recorded as a deposit in the history.</p></div>"
      << "<h3>History</h3><div class='card'>";
    auto& h = a.getHistory();
    if (h.empty()) o << "<div class='empty'>No transactions yet</div>";
    int shown = 0;
    for (int i = (int)h.size() - 1; i >= 0 && shown < 30; i--, shown++) o << txRow(h[i]);
    o << "</div>";
    return o.str();
}
int main() {
    bank.load(DATA_FILE);
    if (bank.empty()) {
        bank.createAccount("677000001", "Alice", "1234");
        bank.createAccount("677000002", "Bob", "4321");
        autosave();
    }

    httplib::Server svr;
    mt19937_64 rng(random_device{}());

    // A page that needs login: shows a flash message if there is one
    auto pageRoute = [](const string& active, function<string(Account&)> body) {
        return [active, body](const httplib::Request& req, httplib::Response& res) {
            lock_guard<mutex> lk(mtx);
            Account* a = auth(req, res);
            if (!a) return;
            bool bad;
            string f = takeFlash(req, bad);
            res.set_content(layout(body(*a), active, f, bad), "text/html");
        };
    };

    // A money action: success goes to /home, an error goes back to the form
    auto doAction = [](const httplib::Request& req, httplib::Response& res,
                       const string& errBack, function<string(Account&)> fn) {
        lock_guard<mutex> lk(mtx);
        Account* a = auth(req, res);
        if (!a) return;
        try {
            string m = fn(*a);
            autosave();
            setFlash(req, m, false);
            res.set_redirect("/home", 303);
        } catch (const exception& e) {
            autosave();
            setFlash(req, e.what(), true);
            res.set_redirect(errBack, 303);
        }
    };

    svr.Get("/", [&](const httplib::Request& req, httplib::Response& res) {
        lock_guard<mutex> lk(mtx);
        if (current(req)) { res.set_redirect("/home"); return; }
        res.set_content(loginPage(), "text/html");
    });

    svr.Get("/register", [&](const httplib::Request&, httplib::Response& res) {
        res.set_content(registerPage(), "text/html");
    });

    svr.Post("/register", [&](const httplib::Request& req, httplib::Response& res) {
        lock_guard<mutex> lk(mtx);
        try {
            bank.createAccount(req.get_param_value("phone"),
                               req.get_param_value("name"),
                               req.get_param_value("pin"));
            autosave();
            res.set_content(loginPage("Account created. Please log in.", false), "text/html");
        } catch (const exception& e) {
            res.set_content(registerPage(e.what(), true), "text/html");
        }
    });

    svr.Post("/login", [&](const httplib::Request& req, httplib::Response& res) {
        lock_guard<mutex> lk(mtx);
        string phone = req.get_param_value("phone");
        string pin = req.get_param_value("pin");
        try {
            bank.login(phone, pin);
            autosave();
            string tok = to_string(rng()) + to_string(rng());
            sessions[tok] = phone;
            res.set_header("Set-Cookie", "token=" + tok + "; Path=/; HttpOnly");
            res.set_redirect("/home", 303);
        } catch (const exception& e) {
            autosave(); // keeps the failed-PIN counter
            res.set_content(loginPage(e.what(), true), "text/html");
        }
    });

    svr.Get("/home", pageRoute("home", homePage));
    svr.Get("/send", pageRoute("send", sendPage));
    svr.Get("/deposit", pageRoute("home", depositPage));
    svr.Get("/withdraw", pageRoute("home", withdrawPage));
    svr.Get("/history", pageRoute("history", historyPage));
    svr.Get("/profile", pageRoute("profile", profilePage));

    svr.Post("/send", [&](const httplib::Request& req, httplib::Response& res) {
        doAction(req, res, "/send", [&](Account& a) {
            a.checkPin(req.get_param_value("pin"));
            double amt = toAmount(req.get_param_value("amount"));
            string to = req.get_param_value("to");
            bank.transfer(a, to, amt);
            return string("Sent ") + money(amt) + " FCFA to " + to;
        });
    });

    svr.Post("/deposit", [&](const httplib::Request& req, httplib::Response& res) {
        doAction(req, res, "/deposit", [&](Account& a) {
            double amt = toAmount(req.get_param_value("amount"));
            bank.deposit(a, amt);
            return string("Deposited ") + money(amt) + " FCFA";
        });
    });

    svr.Post("/withdraw", [&](const httplib::Request& req, httplib::Response& res) {
        doAction(req, res, "/withdraw", [&](Account& a) {
            a.checkPin(req.get_param_value("pin"));
            double amt = toAmount(req.get_param_value("amount"));
            bank.withdraw(a, amt);
            return string("Withdrew ") + money(amt) + " FCFA";
        });
    });

    svr.Get("/logout", [&](const httplib::Request& req, httplib::Response& res) {
        lock_guard<mutex> lk(mtx);
        sessions.erase(getToken(req));
        flashes.erase(getToken(req));
        res.set_redirect("/");
    });

// ---------- Admin routes ----------
    auto adminAction = [&](const httplib::Request& req, httplib::Response& res,
                           function<string(Account&)> fn) {
        lock_guard<mutex> lk(mtx);
        if (!isAdmin(req)) { res.set_redirect("/admin"); return; }
        string phone = req.get_param_value("phone");
        Account* a = bank.find(phone);
        if (!a) {
            setAdminFlash(req, "Account not found", true);
            res.set_redirect("/admin/dashboard", 303);
            return;
        }
        try {
            string m = fn(*a);
            autosave();
            setAdminFlash(req, m, false);
        } catch (const exception& e) {
            setAdminFlash(req, e.what(), true);
        }
        res.set_redirect("/admin/user?phone=" + phone, 303);
    };

    svr.Get("/admin", [&](const httplib::Request& req, httplib::Response& res) {
        lock_guard<mutex> lk(mtx);
        if (isAdmin(req)) { res.set_redirect("/admin/dashboard"); return; }
        res.set_content(adminLoginPage(), "text/html");
    });

    svr.Post("/admin/login", [&](const httplib::Request& req, httplib::Response& res) {
        lock_guard<mutex> lk(mtx);
        static int adminFails = 0;
        if (adminFails >= 5) {
            res.set_content(adminLoginPage("Too many attempts. Restart the server.", true), "text/html");
            return;
        }
        if (req.get_param_value("password") != ADMIN_PASSWORD) {
            adminFails++;
            res.set_content(adminLoginPage("Wrong password", true), "text/html");
            return;
        }
        adminFails = 0;
        string tok = to_string(rng()) + to_string(rng());
        adminSessions.insert(tok);
        res.set_header("Set-Cookie", "adm=" + tok + "; Path=/; HttpOnly");
        res.set_redirect("/admin/dashboard", 303);
    });

    svr.Get("/admin/dashboard", [&](const httplib::Request& req, httplib::Response& res) {
        lock_guard<mutex> lk(mtx);
        if (!isAdmin(req)) { res.set_redirect("/admin"); return; }
        bool bad;
        string f = takeAdminFlash(req, bad);
        res.set_content(adminLayout(adminDashboard(), f, bad), "text/html");
    });

    svr.Get("/admin/user", [&](const httplib::Request& req, httplib::Response& res) {
        lock_guard<mutex> lk(mtx);
        if (!isAdmin(req)) { res.set_redirect("/admin"); return; }
        Account* a = bank.find(req.get_param_value("phone"));
        if (!a) {
            setAdminFlash(req, "Account not found", true);
            res.set_redirect("/admin/dashboard");
            return;
        }
        bool bad;
        string f = takeAdminFlash(req, bad);
        res.set_content(adminLayout(adminUserPage(*a), f, bad), "text/html");
    });

    svr.Post("/admin/toggle", [&](const httplib::Request& req, httplib::Response& res) {
        adminAction(req, res, [&](Account& a) {
            if (a.isLocked()) { a.unlock(); return string("Account unlocked"); }
            a.lock();
            return string("Account locked");
        });
    });

    svr.Post("/admin/resetpin", [&](const httplib::Request& req, httplib::Response& res) {
        adminAction(req, res, [&](Account& a) {
            string pin = req.get_param_value("pin");
            if (pin.size() != 4 || pin.find('|') != string::npos)
                throw MomoError("PIN must be 4 characters, without |");
            a.setPin(pin);
            return string("PIN reset");
        });
    });

    svr.Post("/admin/credit", [&](const httplib::Request& req, httplib::Response& res) {
        adminAction(req, res, [&](Account& a) {
            double amt = toAmount(req.get_param_value("amount"));
            bank.deposit(a, amt);
            return string("Added ") + money(amt) + " FCFA";
        });
    });

    svr.Get("/admin/logout", [&](const httplib::Request& req, httplib::Response& res) {
        lock_guard<mutex> lk(mtx);
        adminSessions.erase(getAdminToken(req));
        adminFlashes.erase(getAdminToken(req));
        res.set_redirect("/");
    });
    cout << "MoMo web running on port 8080. Open http://localhost:8080\n";
    svr.listen("0.0.0.0", 8080);
}
