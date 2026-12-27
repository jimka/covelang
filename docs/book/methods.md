# Methods

In [Text](text.md), you called methods, such as `word.starts_with("ban")`. Now you write your own. This program keeps a bank account that never pays out more than it holds:

```cove
// account.cove
import std::io;

struct Account {
    int balance;
    int payments;
}

impl Account {
    static Account open(int balance) {
        return (Account){ .balance = balance };
    }

    bool can_pay(int amount) const {
        return amount <= self.balance;
    }

    bool pay(int amount) {
        if (!self.can_pay(amount)) {
            return false;
        }

        self.balance -= amount;
        self.payments++;

        return true;
    }
}

int main() {
    Account account = Account::open(500);

    if (account.pay(200)) {
        io::printf("Paid 200, %d left\n", account.balance);
    }

    if (!account.pay(400)) {
        io::write_line("Not enough for 400");
    }

    io::printf("Payments: %d\n", account.payments);

    return 0;
}
```

```console
$ cove run account.cove
Paid 200, 300 left
Not enough for 400
Payments: 1
```

## Functions that belong to a type

A struct says what an account has. `impl Account { … }` says what you can do with one: it holds the functions that belong to the type. The word is short for "implementation".

You call a method with a `.` after a value, as in `account.pay(200)`.

## The value before the dot

`pay` has one parameter, the amount. It also needs to know which account pays. That is `self`: the value before the `.` in the call. In `account.pay(200)`, `self` is `account`, and `self.balance` is the balance of `account`.

`self` is that value itself, not a copy. `self.balance -= amount;` is short for `self.balance = self.balance - amount;`, and it changes the `account` in `main`. Other parameters are copies, so how can this work? The next chapter explains it.

A method can call another one on the same value, as `pay` does with `self.can_pay(amount)`.

## Methods that only read

`can_pay` answers a question and changes nothing. The `const` after its parentheses says so. If a method with `const` tries to change a field of `self`, Cove reports an error. `pay` changes two fields, so it can't have the word.

## Functions without a self

`open` makes an account, so there is no account before the call. `static` in front says that the function has no `self`. You call it on the type, `Account::open(500)`, as you called `random::Rng::from_entropy()` in the guessing game.

`(Account){ .balance = balance }` is an account written in place, without a variable. The type in parentheses says what the braces fill. It looks like a cast, but the braces after it make a new value. `payments` is left out, so it starts at 0.

## Did it work?

`pay` returns `true` if it paid and `false` if it didn't. `if (!account.pay(400))` calls it and tests the answer in one go. If you drop the answer, Cove warns you, as for most functions.

Cove doesn't stop other code from writing `account.balance = 1000000;`. The methods are the agreed way to change an account, and keeping to them is up to you.

## Exercises

1. Write `deposit`, which adds an amount to the balance. It refuses an amount of zero or less, and says whether it worked.
2. Write `is_empty`, which only reads. Where does the `const` go?

[Impl blocks and traits](../spec/3-impl-blocks-and-traits.md) has the exact rules.

Next: [Pointers](pointers.md)
