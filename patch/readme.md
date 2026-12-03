
### Modify sdk files and generate patch files.

```bash
# Generate an idempotent, unified diff for a local cppmcp source change
diff -u build/_deps/cppmcp-src/src/server.cpp patch/cppmcp-src/src/server.cpp > patch/cppmcp-src/src/server.cpp.patch
```