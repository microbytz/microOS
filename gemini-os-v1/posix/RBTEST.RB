# mruby smoke test for Gemini OS
class G
  def hi
    21 * 2
  end
end

puts 'RB:' + (6 * 7).to_s + ':' + G.new.hi.to_s
puts 'MAP:' + [1, 2, 3].map { |x| x * x }.join('_')
puts 'STR:' + 'hello world'.upcase.reverse
puts 'RAT:' + Rational(1, 2).to_s
puts 'BIG:' + (2 ** 100).to_s.length.to_s
puts 'TIME:' + Time.at(0).utc.year.to_s
puts 'EXC:' + begin
  raise 'boom'
rescue => e
  'caught:' + e.message[0, 4]
end
d = Dir.new('/APPS')
n = 0
while (name = d.read)
  n += 1 if name.end_with?('.ELF')
end
d.close
puts 'DIR:' + n.to_s
puts 'IO:' + IO.read('/APPS/RBTEST.RB').length.to_s
puts 'DONE'
