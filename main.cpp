#include <iostream>
#include <fstream>
#include <sstream>
#include <map>
#include <vector>
#include <string>
#include <stdexcept>
#include <ctime>
#include <cstdio>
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

    // ---------- Saving and loading ----------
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
        if (!in) return; // first run: no file yet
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
            } catch (...) { /* skip a damaged line */ }
        }
    }
};

// ---------- Console part (the only place with cin/cout) ----------

const string DATA_FILE = "momo_data.txt";

string ask(const string& label) {
    cout << label;
    string s;
    getline(cin, s);
    return s;
}

double askAmount(const string& label) {
    string s = ask(label);
    try { return stod(s); }
    catch (...) { throw MomoError("Invalid amount"); }
}

void autosave(Bank& bank) {
    try { bank.save(DATA_FILE); }
    catch (const exception& e) { cout << "Warning: " << e.what() << "\n"; }
}

void session(Bank& bank, Account& acc) {
    cout << "\nWelcome, " << acc.getName() << "\n";
    while (true) {
        cout << "\n1.Balance 2.Deposit 3.Withdraw 4.Transfer 5.History 0.Logout";
        string c = ask("\n> ");
        try {
            if (c == "0") return;
            else if (c == "1") cout << "Balance: " << acc.getBalance() << "\n";
            else if (c == "2") { bank.deposit(acc, askAmount("Amount: ")); cout << "Done.\n"; }
            else if (c == "3") { bank.withdraw(acc, askAmount("Amount: ")); cout << "Done.\n"; }
            else if (c == "4") {
                string to = ask("Receiver phone: ");
                double amt = askAmount("Amount: ");
                cout << "Fee: " << bank.transferFee(amt) << "\n";
                bank.transfer(acc, to, amt);
                cout << "Transfer successful.\n";
            }
            else if (c == "5") {
                auto& h = acc.getHistory();
                int start = h.size() > 5 ? h.size() - 5 : 0;
                if (h.empty()) cout << "No transactions yet.\n";
                for (size_t i = start; i < h.size(); i++)
                    cout << h[i].time << " | " << h[i].type << " | " << h[i].amount
                         << " | fee " << h[i].fee << " | " << h[i].other << "\n";
            }
            else cout << "Unknown option.\n";
        } catch (const exception& e) {
            cout << "Error: " << e.what() << "\n";
        }
        autosave(bank);
    }
}

int main() {
    Bank bank;
    bank.load(DATA_FILE);
    if (bank.empty()) {
        // Demo accounts, created only on the very first run
        bank.createAccount("677000001", "Alice", "1234");
        bank.createAccount("677000002", "Bob", "4321");
        autosave(bank);
    }

    while (true) {
        cout << "\n=== MOMO SIMULATOR ===\n1.Register 2.Login 0.Exit";
        string c = ask("\n> ");
        try {
            if (c == "0") break;
            else if (c == "1") {
                string p = ask("Phone: "), n = ask("Name: "), pin = ask("PIN (4 chars): ");
                bank.createAccount(p, n, pin);
                cout << "Account created.\n";
            }
            else if (c == "2") {
                string p = ask("Phone: "), pin = ask("PIN: ");
                Account& acc = bank.login(p, pin);
                session(bank, acc);
            }
        } catch (const exception& e) {
            cout << "Error: " << e.what() << "\n";
        }
        autosave(bank);
    }
    cout << "Goodbye.\n";
}
