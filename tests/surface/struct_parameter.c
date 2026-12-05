struct p { int x; };
int get(struct p v) { return v.x; }
int main(void) { struct p q; q.x = 0; return get(q); }
