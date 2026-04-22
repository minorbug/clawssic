CC = cc
CFLAGS = -Wall -Wextra -std=c99 -DHOST_BUILD -I../../src

TESTS = test_config test_chat

all: $(TESTS)
	@for t in $(TESTS); do echo "=== $$t ==="; ./$$t || exit 1; done

test_config: test_config.c ../../src/config.c
	$(CC) $(CFLAGS) -o $@ $^

test_chat: test_chat.c ../../src/chat.c
	$(CC) $(CFLAGS) -o $@ $^

clean:
	rm -f $(TESTS)

test: all

.PHONY: all test clean
