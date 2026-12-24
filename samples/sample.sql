-- Orders per customer
CREATE TABLE orders (
    id INTEGER PRIMARY KEY,
    note VARCHAR(80) DEFAULT 'it''s new'
);
/* Joins two
   tables */
select c.name, count(*) as total, @limit
from customers c
left join orders o on o.customer_id = c.id and o.total > 12.50
where c.note is not null and c.created::date = '2026-01-01'
group by c.name;
