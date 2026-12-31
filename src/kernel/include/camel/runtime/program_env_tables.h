// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The environment-table protocol of a Program (program.h): attaching the table set a load built,
 * adopting another program's set as a working copy, and recording the module each graph's body
 * reads its names in. They live beside the Program class and not in it because they change with
 * the load and commit protocol while the program's lookup interface is stable; a unit that
 * attaches, adopts or records tables includes this header. The state stays in Program (its own
 * table map and the manager's record): this class is a handle on one program.
 */
#pragma once

#include "camel/core/graph_id.h"

#include <string>
#include <unordered_map>

namespace camel::runtime {
class EnvTable;
class EnvTableSet;
class Program;

/// A handle on the environment-table protocol of one program (see the file note above). The
/// program itself is the object being built or read: the operations that change its tables are
/// reached while it is built, and those that only read take a `const Program` without making it
/// writable here.
class ProgramEnvTables {
  public:
    explicit ProgramEnvTables(const Program &program) : program_(const_cast<Program *>(&program)) {}

    /// The program that attached the environment table set `table` is in (`setEnvTables`): the
    /// program a value carrying that table was made in. A table names no program of its own; the
    /// record is the graph manager's, and this is a reader of it. The answer is nullptr when no
    /// program attached the set, and the returned program may have been freed since (a table
    /// outlives its program): compare the pointer, or ask the graph space before reading it.
    const Program *environmentTableOwner(const EnvTable *table) const;
    /// Attaches the table set the load built and the root table (`rootTable`) the program's root
    /// reads its names in. The manager records both; a program keeps no table pointer of its own.
    void setEnvTables(const EnvTableSet *tables, const EnvTable *rootTable);
    /// A working copy of another program holds the same graphs and the same names: a session's
    /// work table answers a by-name call through the tables of the program it copies, exactly as
    /// that program does, in a table set of its own (`copyEnvTableSet`): a set belongs to one
    /// program, and the copy is a different program.
    void adoptEnvironmentTables(const Program &other);

    /// The module whose table the graph's body reads its names in, carried with the graph when it
    /// was encoded into this program and recorded before the table set is built. It is the
    /// creator's record the compile side reads when it builds the table set (`buildEnvTables`),
    /// not a table record: the table a graph belongs to is derived from the tables themselves
    /// (`enclosingTable`).
    const std::unordered_map<GraphId, std::string> &graphTableModules() const;
    void recordGraphTableModule(GraphId graph, std::string module);

  private:
    Program *program_;
};

} // namespace camel::runtime
