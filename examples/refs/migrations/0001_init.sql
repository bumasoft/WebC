-- The library's two tables, and the seed a first visit finds. Written by hand once,
-- because a project's first migration is the one thing `webc migrate` cannot generate:
-- it is the app's own history.
create table if not exists sections (
  id integer primary key autoincrement,
  name text not null
);
create table if not exists stories (
  id integer primary key autoincrement,
  title text not null,
  section integer not null references sections (id)
);
create index if not exists stories_section on stories (section);

-- A library that opens empty shows nothing about what the relation pattern is. These
-- are the rows a first visit finds, so the first thing you can do here is read one.
insert into sections (id, name) values
  (1, 'Ferry tales'),
  (2, 'Release notes');
insert into stories (id, title, section) values
  (1, 'The last ferry out',        1),
  (2, 'A harbour with no name',    1),
  (3, 'What the tide took',        1),
  (4, 'Version 0.1.0',             2),
  (5, 'The relation pattern',      2);