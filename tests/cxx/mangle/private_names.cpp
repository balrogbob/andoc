class Out { struct In { void f(); static int s; }; In make(In); typedef int T; T g(); static T v; enum E { a }; static E e; };
Out::In Out::make(In x) { return x; } Out::T Out::g() { return 1; } Out::T Out::v = 2; Out::E Out::e = Out::a; void Out::In::f() {} int Out::In::s;
