CC = gcc
CFLAGS = -Wall -O2 -g $(shell pkg-config --cflags gtk4 gtksourceview-5) \
         -Ivendor/tree-sitter-java \
         -Ivendor/tree-sitter-java/tree_sitter
LIBS = $(shell pkg-config --libs gtk4 gtksourceview-5) -ltree-sitter

SRCS = src/main.c src/editor.c src/indexer.c src/autocomplete.c src/search.c
OBJS = $(SRCS:.c=.o)

# tree-sitter Java grammar (compiled from vendored source)
TS_JAVA_OBJS = vendor/tree-sitter-java/parser.o vendor/tree-sitter-java/scanner.o

TARGET = microjeditor

all: $(TARGET)

$(TARGET): $(OBJS) $(TS_JAVA_OBJS)
	$(CC) -o $(TARGET) $(OBJS) $(TS_JAVA_OBJS) $(LIBS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

# Build the vendored grammar with relaxed warnings
vendor/tree-sitter-java/parser.o: vendor/tree-sitter-java/parser.c
	$(CC) -O2 -w -Ivendor/tree-sitter-java -Ivendor/tree-sitter-java/tree_sitter -c $< -o $@

vendor/tree-sitter-java/scanner.o: vendor/tree-sitter-java/scanner.c
	$(CC) -O2 -w -Ivendor/tree-sitter-java -Ivendor/tree-sitter-java/tree_sitter -c $< -o $@

clean:
	rm -f $(OBJS) $(TS_JAVA_OBJS) $(TARGET)

run: all
	./$(TARGET)

.PHONY: all clean run
