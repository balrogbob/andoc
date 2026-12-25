template<bool B, class T = void> struct ei { using type = T; }; template<class T> struct ei<false, T> {}; template<bool B, class T = void> using ei_t = typename ei<B, T>::type;
template<bool B> struct bc { static const bool value = B; };
template<class... Ts> using all_of = bc<(Ts::value && ...)>; template<class... Ts> using lall = bc<(... || Ts::value)>; template<class... Ts> using iall = bc<(true && ... && Ts::value)>; template<class... Ts> using jall = bc<(Ts::value && ... && true)>; template<class T> struct neg : bc<!T::value> {};
template<class T> struct a1 : bc<true> {}; template<class T> struct a2 : bc<true> {}; template<class T, class U> struct both : bc<true> {};
template<class T> void f1(T, bc<all_of<a1<T>, a2<T>>::value>) {}
template<class T> void f2(T, bc<all_of<neg<a1<T>>, a2<T>, a1<T>>::value>*) {}
template<class T> ei_t<all_of<a1<T>, a2<T>>::value> f3(T) {}
template<class T> void f4(T, bc<all_of<a1<T>>::value>) {}
template<class T> void f5(T, bc<lall<a1<T>, a2<T>, a1<T>>::value>) {}
template<class T> void f6(T, bc<iall<a1<T>, a2<T>>::value>) {}
template<class T> void f7(T, bc<jall<a1<T>, a2<T>>::value>) {}
template<class T> void f8(T, all_of<a1<T>, a2<T>>) {}
template<class... T> void f9(all_of<a1<T>...>, T...) {}
void g() { f1(1, {}); f2(1, 0); f3(1); f4(1, {}); f5(1, {}); f6(1, {}); f7(1, {}); f8(1, {}); f9<int, int>({}, 1, 2); }
