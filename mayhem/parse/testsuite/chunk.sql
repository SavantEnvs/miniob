create table v(id int, x float);
insert into v values(1, 2.5);
insert into v values(2, 3.5);
set execution_mode = "chunk_iterator";
select id, x from v;
explain select id from v where x > 1.0;
analyze table v;
