# Uses the modules named on the command line, all built from ext.cpp, together.
import importlib
import sys

mods = [importlib.import_module(n) for n in sys.argv[1:]]
LENGTH = len('text that is too long for the small string of either library')


def raises(kind, f, *args):
    try:
        f(*args)
    except kind as e:
        return str(e)
    raise AssertionError('no %s' % kind.__name__)


def key(x):
    raise KeyError('k%d' % x)


for a in mods:
    assert a.call(lambda x: x * 2, 5) == 10 + LENGTH
    assert a.catches(key).startswith('KeyError'), a.catches(key)
    assert raises(KeyError, a.call, key, 3) == "'k3'"
    raises(KeyError, a.rethrow, key)
    assert raises(a.Own, a.own, 4) == 'own 4'
    raises(IndexError, a.out_of_range)
    raises(TypeError, a.call, 'x', 1)
    assert a.io({'b': [1.5, 2], 'a': [3e100]}) == 'a:3e+100 b:1.5 2 '
    assert a.threads() == 4000
    a.print()
    for b in mods:                       # an exception of b's through Python and a's frames
        assert 'own 9' in a.catches(lambda x: b.own(9))
        assert 'own 6' in raises(RuntimeError, a.call, lambda x: b.own(6), 1)
        assert 'own 8' in raises(RuntimeError, a.call, lambda x: b.call(lambda y: a.own(y), 8), 1)
        assert b.call(lambda x: a.call(lambda y: y, x), 1) == 1 + 2 * LENGTH
    o = a.Obj(3)
    o.code = 5
    assert o.code == 5
assert all(a.live() == 0 for a in mods)
