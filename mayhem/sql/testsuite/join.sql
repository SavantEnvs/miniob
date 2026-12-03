create table a(id int, v int);
create table b(id int, w char(8));
insert into a values(1,10);
insert into a values(2,20);
insert into b values(1,"x");
select * from a, b where a.id = b.id;
select a.id, b.w from a inner join b on a.id = b.id;
explain select * from a, b where a.id = b.id;
select id, v from a where v > 5 and id < 3;
