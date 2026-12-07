# MoMo Simulator

A mobile money simulator written in C++, inspired by apps like MTN MoMo and Orange Money. It runs on a phone with Termux.

## Features
- Register and login with a 4-digit PIN (account locks after 3 wrong tries)
- Deposit, withdraw, and transfer money (1% fee above 1000 FCFA)
- Transaction history
- Data saved to a file between runs
- Web interface with several pages (Home, Send, History, Profile)
- Admin area: dashboard, user list, lock/unlock accounts, reset PIN, add money

## Build and run
    curl -O https://raw.githubusercontent.com/yhirose/cpp-httplib/master/httplib.h
    clang++ -std=c++17 -o momoweb web.cpp -pthread
    ./momoweb

Open http://localhost:8080 in a browser.
Admin area: http://localhost:8080/admin

## Demo accounts
- 677000001 / PIN 1234 (Alice)
- 677000002 / PIN 4321 (Bob)

## Note
This is a learning project. PINs are stored in plain text and there is no HTTPS, so do not use it with real money.
